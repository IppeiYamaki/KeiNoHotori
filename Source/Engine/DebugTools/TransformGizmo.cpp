#include "Engine/DebugTools/TransformGizmo.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Components/Rigidbody.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/GameObjectBounds.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Ray.h"
#include "Engine/Utility/Math/ScreenProjection.h"
#include "Engine/Utility/Math/Vector4.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kAxisPixels = 100.0f;          ///< 軸の画面の長さ（px）。回転の輪の半径も同じ
        constexpr float kAxisStartRatio = 0.1f;        ///< 軸の線と当たりの始まり（全長に対する割合。中心の近くは当たらない）
        constexpr float kGrabDistancePixels = 12.0f;   ///< 軸を掴む、線からの距離（px）
        constexpr float kArrowHalfPixels = 6.0f;       ///< 先の三角の大きさの半分（px。三角は先の前後 6 px、幅 12 px）
        constexpr float kArrowGrabPixels = 12.0f;      ///< 先から延ばす当たりの長さ（px）
        constexpr float kPlaneMin = 0.5f;              ///< 面の四角の、軸の全長に対する内側の端
        constexpr float kPlaneMax = 0.8f;              ///< 面の四角の、外側の端
        constexpr float kAxisVisibleRatio = 0.2f;      ///< 画面の長さが全長のこの割合以下の軸は出さない（視線に近い軸）
        constexpr float kPlaneVisibleRatio = 0.25f;    ///< 2 軸の平行四辺形の面積が、最大（全長の 2 乗）のこの割合以下の面は出さない（真横の面）
        constexpr float kMinDragSine = 0.05f;          ///< ドラッグの間、レイと軸・面の角の sin がこれ未満のフレームは動かさない（約 2.9 度）
        constexpr float kRoundStepsPerMeter = 1000.0f; ///< 離したときに丸める刻み（0.001 m）
        constexpr float kLineThickness = 3.0f;         ///< 軸の線と輪の太さ（px）
        constexpr float kPlaneOutlineThickness = 1.0f; ///< 面の四角の縁の太さ（px）
        constexpr float kPlaneFillAlpha = 0.38f;       ///< 面の四角と回転の扇の塗りのアルファ

        constexpr float kRingGrabPixels = 8.0f;                             ///< 輪を掴む、輪の辺からの距離（px）
        constexpr float kRingFrontTolerance = 0.1f;                         ///< 輪の点がカメラに向いた側か: 中心からの向きとカメラへの向きの内積がこれの負より大きい（軸が物からカメラへの向きにそろう輪は全周が出る）
        constexpr float kPlaneDragMinCosine = 0.2f;                         ///< 掴んだときのレイと輪の軸の角の |cos| がこれ以上なら輪の平面の角で回し、未満なら画面の接線で回す
        constexpr float kTangentSampleRadians = 0.01f;                      ///< 画面の接線を求めるときの、輪の上の前後の角
        constexpr float kGuideThickness = 1.0f;                             ///< 回転の扇の、中心から掴んだ所と今の所への線の太さ（px）
        constexpr float kRotationRoundStepsPerDegree = 100.0f;              ///< 離したときに丸める回転の刻み（0.01 度。インスペクターの欄の %.2f と同じ）
        constexpr float kMaxRoundingDegrees = 0.02f;                        ///< 丸めた回転が元の回転からこれより離れるなら、丸めない（3 成分の 0.005 度のずれを足しても 0.015 度）
        constexpr float kScaleRoundSteps = 1000.0f;                         ///< 離したときに丸める大きさの刻み（0.001。インスペクターの欄の %.3f と同じ）
        constexpr float kScaleEndRadiusPixels = 6.0f;                       ///< 大きさの軸の先の丸の半径（px）
        constexpr float kScaleCenterRadiusPixels = 6.0f;                    ///< 大きさの中心の丸の半径（px）
        constexpr float kUniformGrabPixels = kAxisStartRatio * kAxisPixels; ///< 大きさの中心（一様）を掴む、中心からの距離（px。軸の当たりの始まりと同じ）
        constexpr float kUniformFactorPerPixel = 0.01f;                     ///< 一様の大きさ: 画面の右へ 1 px で倍率が増える量（100 px で 2 倍）
        constexpr float kMinScaleFactor = 0.001f;                           ///< 大きさの倍率の下限（0 と負にしない）
        constexpr float kMinScaleGrabRatio = 0.05f;                         ///< 大きさの軸を掴める、掴んだ点の直線の上の位置の下限（全長に対する割合。比の分母が小さすぎないように）

        /// @brief 軸の色（X、Y、Z）と、当たっている取っ手・掴んでいる取っ手の色。
        constexpr std::array<Vector4, 3> kAxisColors = { Vector4(0.95f, 0.25f, 0.25f, 1.0f), Vector4(0.3f, 0.85f, 0.3f, 1.0f), Vector4(0.3f, 0.5f, 1.0f, 1.0f) };
        constexpr Vector4 kActiveColor(1.0f, 0.75f, 0.15f, 1.0f);
        /// @brief 大きさの中心の丸の色と、ドラッグの間に残す元の長さの線の色。
        constexpr Vector4 kScaleCenterColor(0.85f, 0.85f, 0.85f, 1.0f);
        constexpr Vector4 kScaleOriginalColor(0.55f, 0.55f, 0.55f, 0.6f);

        /// @brief ワールドの軸（X、Y、Z）。
        constexpr std::array<Vector3, 3> kAxes = { Vector3::Right(), Vector3::Up(), Vector3::Forward() };

        [[nodiscard]] float Cross(const Vector2& a, const Vector2& b) { return a.x * b.y - a.y * b.x; }

        /// @brief value を step の倍数に丸める。
        [[nodiscard]] float Snap(float value, float step) { return std::round(value / step) * step; }

        [[nodiscard]] bool IsMoveAxis(GizmoPart part) { return part == GizmoPart::AxisX || part == GizmoPart::AxisY || part == GizmoPart::AxisZ; }

        /// @brief 取っ手の軸の番号（軸と輪と大きさの軸はその軸、面は法線の軸。YZ は X。大きさの中心と None は使わない）。
        [[nodiscard]] std::size_t GetAxisIndex(GizmoPart part) {
            switch (part) {
            case GizmoPart::AxisX:
            case GizmoPart::PlaneYZ:
            case GizmoPart::RingX:
            case GizmoPart::ScaleX:
                return 0;
            case GizmoPart::AxisY:
            case GizmoPart::PlaneZX:
            case GizmoPart::RingY:
            case GizmoPart::ScaleY:
                return 1;
            case GizmoPart::AxisZ:
            case GizmoPart::PlaneXY:
            case GizmoPart::RingZ:
            case GizmoPart::ScaleZ:
            case GizmoPart::ScaleUniform:
            case GizmoPart::None:
                break;
            }
            return 2;
        }

        [[nodiscard]] GizmoPart ToPart(GizmoPart first, std::size_t index) { return static_cast<GizmoPart>(static_cast<std::uint8_t>(first) + index); }

        /// @brief 取っ手の 3 本の軸（ワールドの向き）。回転なしならワールドの軸をそのまま返す（23 の移動と同じ値にする）。
        [[nodiscard]] std::array<Vector3, 3> RotateAxes(const Quaternion& rotation) {
            if (rotation == Quaternion::Identity()) {
                return kAxes;
            }
            return { rotation.Rotate(kAxes[0]).Normalized(), rotation.Rotate(kAxes[1]).Normalized(), rotation.Rotate(kAxes[2]).Normalized() };
        }

        /// @brief 操作と軸の向きから、取っ手の軸の向き（ワールドの回転）を決める（大きさはいつもローカル）。
        [[nodiscard]] Quaternion GetAxesRotation(const Transform& transform, GizmoOperation operation, GizmoSpace space) {
            if (operation == GizmoOperation::Scale || space == GizmoSpace::Local) {
                return transform.GetWorldRotation().Normalized();
            }
            return Quaternion::Identity();
        }

        /// @brief 輪の上の角 angle の点の、中心からの向き（軸 i+1 から軸 i+2 の向きへ回す。この向きは、FromAxisAngle(軸 i, +θ) で回す向き）。
        [[nodiscard]] Vector3 GetRingDirection(const std::array<Vector3, 3>& axes, std::size_t index, float angle) {
            return axes[(index + 1) % 3] * std::cos(angle) + axes[(index + 2) % 3] * std::sin(angle);
        }

        /// @brief 近い面と遠い面の深さ（クリップの w）。
        struct DepthRange final {
            float m_nearDepth = 0.0f; ///< 近い面
            float m_farDepth = 0.0f;  ///< 遠い面
        };

        /// @brief 射影の行列から、近い面と遠い面の深さを求める（左手系の透視投影: near = -P(3,2) / P(2,2)、far = P(3,2) / (1 - P(2,2))）。
        /// @param projection 射影の行列
        /// @return 近い面と遠い面。求められないとき（形の違う行列）は、近い面を 0、遠い面を +inf にする
        [[nodiscard]] DepthRange GetDepthRange(const Matrix& projection) {
            const float scaleZ = projection.Get(2, 2);
            const float offsetZ = projection.Get(3, 2);
            const float nearDepth = -offsetZ / scaleZ;
            const float farDepth = offsetZ / (1.0f - scaleZ);
            DepthRange range;
            range.m_nearDepth = std::isfinite(nearDepth) && nearDepth > 0.0f ? nearDepth : 0.0f;
            range.m_farDepth = std::isfinite(farDepth) && farDepth > range.m_nearDepth ? farDepth : std::numeric_limits<float>::infinity();
            return range;
        }

        /// @brief 面の番号を、描く順（四角の中心が奥の面から）に並べる。深さが同じなら番号の順（後に描く物が上）。
        [[nodiscard]] std::array<std::size_t, 3> GetPlaneDrawOrder(const GizmoLayout& layout) {
            std::array<std::size_t, 3> order = { 0, 1, 2 };
            std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return layout.m_planeDepths[a] > layout.m_planeDepths[b]; });
            return order;
        }

        /// @brief 点が凸の四角の中か（縁の上も中。向きはどちら回りでもよい）。
        [[nodiscard]] bool IsInsideConvexQuad(const std::array<Vector2, 4>& corners, const Vector2& point) {
            bool hasPositive = false;
            bool hasNegative = false;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const Vector2& a = corners[i];
                const Vector2& b = corners[(i + 1) % corners.size()];
                const float side = Cross(b - a, point - a);
                hasPositive = hasPositive || side > 0.0f;
                hasNegative = hasNegative || side < 0.0f;
            }
            return !(hasPositive && hasNegative);
        }

        /// @brief 画面の点に当たる、最も近い軸（移動の矢印と大きさの軸で同じ当たり）。
        /// @return 軸の番号（当たらなければ std::nullopt）。線分（全長の 0.1 から、先の 12 px まで）に射影した位置が範囲の中で、線からの距離が 12 px 未満の、最も近い軸
        [[nodiscard]] std::optional<std::size_t> TryPickAxisIndex(const GizmoLayout& layout, const Vector2& point) {
            std::optional<std::size_t> best;
            float bestDistance = kGrabDistancePixels;
            for (std::size_t i = 0; i < 3; ++i) {
                if (!layout.m_isAxisVisible[i]) {
                    continue;
                }
                const Vector2 along = layout.m_axisEnds[i] - layout.m_axisStarts[i];
                const float length = along.Length();
                if (!(length > 0.0f)) {
                    continue;
                }
                const Vector2 direction = along / length;
                const Vector2 fromStart = point - layout.m_axisStarts[i];
                const float position = fromStart.Dot(direction);
                if (position < 0.0f || position > length + kArrowGrabPixels) {
                    continue;
                }
                const float distance = std::fabs(Cross(direction, fromStart));
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = i;
                }
            }
            return best;
        }

        /// @brief 輪の上で画面の点に最も近い所。
        struct RingHit final {
            float m_distance = 0.0f; ///< 画面の距離（px）
            float m_angle = 0.0f;    ///< 輪の上の角（ラジアン。GetRingDirection の angle）
        };

        /// @brief 輪 index の、カメラに向いた側の辺（両端が向いた側）のうち、point に最も近い所。
        /// @return 最も近い所（向いた側の辺が無ければ std::nullopt）
        [[nodiscard]] std::optional<RingHit> TryGetClosestRingPoint(const GizmoLayout& layout, std::size_t index, const Vector2& point) {
            if (!layout.m_hasRingPoints[index]) {
                return std::nullopt;
            }
            const auto& points = layout.m_ringPoints[index];
            const auto& isFront = layout.m_isRingPointFront[index];
            std::optional<RingHit> best;
            for (std::size_t j = 0; j < kGizmoRingPointCount; ++j) {
                const std::size_t next = (j + 1) % kGizmoRingPointCount;
                if (!isFront[j] || !isFront[next]) {
                    continue;
                }
                const Vector2 edge = points[next] - points[j];
                const float lengthSquared = edge.Dot(edge);
                const float t = lengthSquared > 0.0f ? std::clamp((point - points[j]).Dot(edge) / lengthSquared, 0.0f, 1.0f) : 0.0f;
                const float distance = (point - (points[j] + edge * t)).Length();
                if (!best.has_value() || distance < best->m_distance) {
                    const float angle = 2.0f * Math::kPi * (static_cast<float>(j) + t) / static_cast<float>(kGizmoRingPointCount);
                    best = RingHit{ distance, angle };
                }
            }
            return best;
        }

        /// @brief Kinematic でない Rigidbody の速度と角速度を 0 にする（掴んでいる間に重力の速度が溜まって、離したときに飛ばないように）。
        void StopBody(GameObject& target) {
            Rigidbody* body = target.FindComponent<Rigidbody>();
            if (body != nullptr && !body->IsKinematic()) {
                body->SetVelocity(Vector3::Zero());
                body->SetAngularVelocity(Vector3::Zero());
            }
        }

        /// @brief value を steps 分の 1 の刻みに丸める（-0 は 0 にする）。
        [[nodiscard]] float RoundToSteps(float value, float steps) {
            const float rounded = std::round(value * steps) / steps;
            return rounded == 0.0f ? 0.0f : rounded;
        }

        /// @brief ローカルの位置を 0.001 m 刻みに丸める（-0 は 0 にする）。
        void RoundLocalPosition(Transform& transform) {
            const Vector3& local = transform.GetLocalPosition();
            const Vector3 rounded(RoundToSteps(local.x, kRoundStepsPerMeter), RoundToSteps(local.y, kRoundStepsPerMeter), RoundToSteps(local.z, kRoundStepsPerMeter));
            if (IsFinite(rounded)) {
                transform.SetLocalPosition(rounded);
            }
        }

        /// @brief ローカルの回転を、ToEuler の度で 0.01 刻みに丸めて FromEuler で戻す（ずれは各成分 0.005 度以下）。
        /// @note  ToEuler は、pitch が ±90 度のごく近く（約 0.08 度の内）では roll を 0 にして yaw にまとめるので、FromEuler に戻すと元の回転と合わない。
        ///        丸めた回転が元の回転から kMaxRoundingDegrees より離れるときは、丸めずに残す（物が跳ばないように）。
        void RoundLocalRotation(Transform& transform) {
            const Quaternion original = transform.GetLocalRotation().Normalized();
            const Vector3 radians = original.ToEuler();
            const auto round = [](float angle) { return Math::ToRadians(RoundToSteps(Math::ToDegrees(angle), kRotationRoundStepsPerDegree)); };
            const Vector3 rounded(round(radians.x), round(radians.y), round(radians.z));
            if (!IsFinite(rounded)) {
                return;
            }
            const Quaternion roundedRotation = Quaternion::FromEuler(rounded.x, rounded.y, rounded.z);
            // 2 つの回転の差の角（差の四元数の、ベクトルの部分の長さと w から求める。内積の acos より、小さな角で桁が落ちにくい）
            const Quaternion difference = roundedRotation * original.Inverse();
            const float halfSine = std::sqrt(difference.x * difference.x + difference.y * difference.y + difference.z * difference.z);
            const float differenceDegrees = Math::ToDegrees(2.0f * std::atan2(halfSine, std::fabs(difference.w)));
            if (std::isfinite(differenceDegrees) && differenceDegrees <= kMaxRoundingDegrees) {
                transform.SetLocalRotation(roundedRotation);
            }
        }

        /// @brief ローカルの大きさを 0.001 刻みに丸める（0 でない成分は 0 にせず、元の符号で 0.001 にする）。
        void RoundLocalScale(Transform& transform) {
            const Vector3& local = transform.GetLocalScale();
            const auto round = [](float value) {
                const float rounded = RoundToSteps(value, kScaleRoundSteps);
                return rounded == 0.0f && value != 0.0f ? std::copysign(1.0f / kScaleRoundSteps, value) : rounded;
            };
            const Vector3 rounded(round(local.x), round(local.y), round(local.z));
            if (IsFinite(rounded)) {
                transform.SetLocalScale(rounded);
            }
        }

        [[nodiscard]] ImU32 ToImColor(const Vector4& color, float alpha) { return ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, alpha)); }
        [[nodiscard]] ImVec2 ToImVec2(const Vector2& value) { return ImVec2(value.x, value.y); }

        /// @brief 取っ手を描く間の、描画リストの切り抜きと原点（8c-1）。作るときに画面（ギズモを出す窓の絵）の矩形の切り抜きを積んで、頂点の数を覚え、壊すときに、
        ///        その間に積んだ頂点を画面の左上へずらして切り抜きを戻す（取っ手の形は画面の画素で作るので、ずらすのはこの 1 か所）。
        class GizmoDrawScope final {
        public:
            GizmoDrawScope(ImDrawList& drawList, const Vector2& screenOrigin, const Vector2& screenSize)
                : m_drawList(drawList)
                , m_origin(ToImVec2(screenOrigin))
                , m_firstVertex(drawList.VtxBuffer.Size) {
                drawList.PushClipRect(m_origin, ToImVec2(screenOrigin + screenSize), true);
            }
            ~GizmoDrawScope() {
                for (int i = m_firstVertex; i < m_drawList.VtxBuffer.Size; ++i) {
                    m_drawList.VtxBuffer[i].pos.x += m_origin.x;
                    m_drawList.VtxBuffer[i].pos.y += m_origin.y;
                }
                m_drawList.PopClipRect();
            }
            GizmoDrawScope(const GizmoDrawScope&) = delete;
            GizmoDrawScope& operator=(const GizmoDrawScope&) = delete;

        private:
            ImDrawList& m_drawList;
            ImVec2 m_origin;
            int m_firstVertex = 0;
        };

        /// @brief 軸の線と、先の三角を積む。
        /// @note  ImGui の塗りは時計回り（画面の y は下向き）で積む（反時計回りでは縁のぼかしが内向きになる。imgui.h の ImDrawList の注釈）。
        void AddArrow(ImDrawList& drawList, const Vector2& start, const Vector2& end, ImU32 color) {
            drawList.AddLine(ToImVec2(start), ToImVec2(end), color, kLineThickness);
            const Vector2 along = end - start;
            const float length = along.Length();
            if (!(length > 0.0f)) {
                return;
            }
            const Vector2 forward = along / length * kArrowHalfPixels;
            const Vector2 side(-forward.y, forward.x); // 先、後ろ + side、後ろ - side の順が時計回り
            const Vector2 back = end - forward;
            drawList.AddTriangleFilled(ToImVec2(end + forward), ToImVec2(back + side), ToImVec2(back - side), color);
        }

        /// @brief 塗った三角を、画面で時計回りになる順に並べ替えて積む。
        void AddClockwiseTriangle(ImDrawList& drawList, const Vector2& a, const Vector2& b, const Vector2& c, ImU32 color) {
            if (Cross(b - a, c - a) >= 0.0f) {
                drawList.AddTriangleFilled(ToImVec2(a), ToImVec2(b), ToImVec2(c), color);
            }
            else {
                drawList.AddTriangleFilled(ToImVec2(a), ToImVec2(c), ToImVec2(b), color);
            }
        }
    } // namespace

    bool TransformGizmo::HandlePointer(GameObject* target, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer) {
        if (target == nullptr || !shownView.m_hasCamera) {
            CancelDrag();
            return false;
        }
        if (IsDragging()) {
            if (target->GetHandle() != m_target) {
                CancelDrag(); // 選ぶ物が変わった
                return false;
            }
            Transform& transform = target->GetTransform();
            if (!pointer.m_isLeftDown) {
                // 離したフレーム（Input のマウスは返す）。インスペクターの欄と同じ桁に丸める
                switch (m_dragOperation) {
                case GizmoOperation::Move:
                    RoundLocalPosition(transform);
                    break;
                case GizmoOperation::Rotate:
                    RoundLocalRotation(transform);
                    // Center で回したときは、位置も書いたので、位置も丸める（8c-2c）
                    if (m_hasDragWrittenPosition) {
                        RoundLocalPosition(transform);
                    }
                    break;
                case GizmoOperation::Scale:
                    RoundLocalScale(transform);
                    break;
                }
                CancelDrag();
                return false;
            }
            switch (m_dragOperation) {
            case GizmoOperation::Move:
                if (const std::optional<Vector3> position = TryGetDraggedPosition(pointer)) {
                    transform.TrySetWorldPosition(*position);
                }
                break;
            case GizmoOperation::Rotate:
                UpdateDragAngle(pointer);
                ApplyDragRotation(transform, pointer.m_isCtrlDown);
                break;
            case GizmoOperation::Scale:
                if (const std::optional<float> factor = TryGetDraggedScaleFactor(pointer)) {
                    m_dragRawScaleFactor = *factor;
                }
                ApplyDragScale(transform, pointer.m_isCtrlDown);
                break;
            }
            StopBody(*target);
            return true;
        }

        // 掴み始め: 左を押したフレームで、ImGui がマウスを使っておらず、Alt（回り込み）とほかのボタン（カメラのドラッグ）が無いとき
        if (!pointer.m_isLeftPressed || !pointer.m_isPositionValid || pointer.m_isOverImGui || pointer.m_isAltDown || pointer.m_isOtherButtonDown) {
            return false;
        }
        Transform& transform = target->GetTransform();
        const GizmoOperation operation = m_operation;
        // 位置を書くのは移動だけ（回転と大きさは、祖先の大きさが 0 でも書ける）
        if (operation == GizmoOperation::Move && !transform.CanSetWorldPosition()) {
            return false;
        }
        const Vector3 start = transform.GetWorldPosition();
        // ギズモを置く所（8c-2c。Center は Mesh の境界の箱の中心）。軸の直線、面、輪はこの点を通す
        const Vector3 origin = FindGizmoOrigin(*target, m_pivotMode);
        const Quaternion axesRotation = GetAxesRotation(transform, operation, m_space);
        const std::optional<GizmoLayout> layout = TryBuildLayout(origin, shownView, screenSize, axesRotation);
        if (!layout.has_value()) {
            return false;
        }
        const GizmoPart part = PickPart(*layout, pointer.m_position, operation);
        if (part == GizmoPart::None) {
            return false;
        }
        // 掴み始めの関数が使う値を先に入れる（掴めなければ m_dragPart は None のままなので、残っても使わない）
        m_dragAxesRotation = axesRotation;
        m_dragStartPosition = start;
        m_dragOrigin = origin;
        m_dragPivotMode = m_pivotMode;
        m_hasDragWrittenPosition = false;
        m_dragStartRotation = transform.GetWorldRotation();
        m_dragStartScale = transform.GetLocalScale();
        m_dragStartPointer = pointer.m_position;
        bool isStarted = false;
        switch (operation) {
        case GizmoOperation::Move:
            isStarted = TryStartMove(*layout, part, shownView, screenSize, pointer);
            break;
        case GizmoOperation::Rotate:
            isStarted = TryStartRotation(*layout, part, shownView, screenSize, pointer);
            break;
        case GizmoOperation::Scale:
            isStarted = TryStartScale(*layout, part, shownView, screenSize, pointer);
            break;
        }
        if (!isStarted) {
            return false;
        }
        m_target = target->GetHandle();
        m_dragPart = part;
        m_dragOperation = operation;
        m_dragView = shownView.m_view;
        m_dragProjection = shownView.m_projection;
        m_dragScreenSize = screenSize;
        StopBody(*target);
        return true;
    }

    bool TransformGizmo::TryStartMove(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer) {
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, screenSize, shownView.m_view, shownView.m_projection);
        if (!ray.has_value()) {
            return false;
        }
        const Vector3& axis = layout.m_axes[GetAxisIndex(part)];
        if (IsMoveAxis(part)) {
            const std::optional<float> lineParameter = ray->TryGetClosestLineParameter(m_dragOrigin, axis);
            if (!lineParameter.has_value() || ray->GetDirection().Cross(axis).Length() < kMinDragSine) {
                return false;
            }
            m_dragStartLineParameter = *lineParameter;
            return true;
        }
        const std::optional<float> distance = ray->TryIntersectPlane(m_dragOrigin, axis);
        if (!distance.has_value() || std::fabs(ray->GetDirection().Dot(axis)) < kMinDragSine) {
            return false;
        }
        m_dragStartPlanePoint = ray->GetPoint(*distance);
        return true;
    }

    bool TransformGizmo::TryStartRotation(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer) {
        const std::size_t index = GetAxisIndex(part);
        const std::optional<RingHit> hit = TryGetClosestRingPoint(layout, index, pointer.m_position);
        if (!hit.has_value()) {
            return false;
        }
        m_dragRingStartAngle = hit->m_angle;
        m_dragAngle = 0.0f;
        m_dragAppliedAngle = 0.0f;
        const Vector3& axis = layout.m_axes[index];
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, screenSize, shownView.m_view, shownView.m_projection);
        if (!ray.has_value()) {
            return false;
        }
        // 輪がカメラに向いていれば、輪の平面の上の角で回す（掴んだ点がカーソルの下に残る）
        if (std::fabs(ray->GetDirection().Dot(axis)) >= kPlaneDragMinCosine) {
            if (const std::optional<float> distance = ray->TryIntersectPlane(m_dragOrigin, axis)) {
                Vector3 direction = ray->GetPoint(*distance) - m_dragOrigin;
                direction = direction - axis * direction.Dot(axis);
                const float length = direction.Length();
                if (length > Math::kEpsilon) {
                    m_isTangentDrag = false;
                    m_dragPreviousDirection = direction / length;
                    // 扇の始まりも交わりの向きにする（斜めの輪では、画面で最も近い輪の点の向きと交わりの向きがずれるため）
                    const float startAngle = std::atan2(m_dragPreviousDirection.Dot(layout.m_axes[(index + 2) % 3]), m_dragPreviousDirection.Dot(layout.m_axes[(index + 1) % 3]));
                    if (std::isfinite(startAngle)) {
                        m_dragRingStartAngle = startAngle;
                    }
                    return true;
                }
            }
        }
        // 真横に近い輪（平面の交わりが遠くへ飛ぶ）は、掴んだ所の輪の画面の接線の向きのカーソルの動きで回す
        const std::array<Vector3, 3> axes = layout.m_axes;
        const float radius = layout.m_worldLength;
        const std::optional<ScreenPoint> before = TryProjectToScreen(m_dragOrigin + GetRingDirection(axes, index, hit->m_angle - kTangentSampleRadians) * radius,
            screenSize, shownView.m_view, shownView.m_projection);
        const std::optional<ScreenPoint> after = TryProjectToScreen(m_dragOrigin + GetRingDirection(axes, index, hit->m_angle + kTangentSampleRadians) * radius,
            screenSize, shownView.m_view, shownView.m_projection);
        if (!before.has_value() || !after.has_value()) {
            return false;
        }
        const Vector2 tangent = after->m_position - before->m_position;
        const float tangentLength = tangent.Length();
        if (!(tangentLength > Math::kEpsilon)) {
            return false; // 輪が画面で点に見える所
        }
        m_isTangentDrag = true;
        m_dragTangent = tangent / tangentLength;
        return true;
    }

    bool TransformGizmo::TryStartScale(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer) {
        m_dragRawScaleFactor = 1.0f;
        m_dragScaleFactor = 1.0f;
        if (part == GizmoPart::ScaleUniform) {
            return true; // 画面の x の差だけで決める
        }
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, screenSize, shownView.m_view, shownView.m_projection);
        if (!ray.has_value()) {
            return false;
        }
        const Vector3& axis = layout.m_axes[GetAxisIndex(part)];
        const std::optional<float> lineParameter = ray->TryGetClosestLineParameter(m_dragOrigin, axis);
        // 比の分母（掴んだ点の直線の上の位置）が小さすぎると、少しの動きで大きさが跳ぶので掴まない
        if (!lineParameter.has_value() || ray->GetDirection().Cross(axis).Length() < kMinDragSine || *lineParameter < kMinScaleGrabRatio * layout.m_worldLength) {
            return false;
        }
        m_dragStartLineParameter = *lineParameter;
        return true;
    }

    std::optional<Vector3> TransformGizmo::TryGetDraggedPosition(const GizmoPointer& pointer) const {
        if (!pointer.m_isPositionValid) {
            return std::nullopt;
        }
        // 掴んだフレームのカメラで解く（前のフレームのカメラで解くと、カメラが物と一緒に動くとき、カーソルを止めても毎フレーム同じだけ進み続ける）
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, m_dragScreenSize, m_dragView, m_dragProjection);
        if (!ray.has_value()) {
            return std::nullopt;
        }
        const std::array<Vector3, 3> axes = RotateAxes(m_dragAxesRotation);
        const std::size_t index = GetAxisIndex(m_dragPart);
        const Vector3& axis = axes[index];
        Vector3 offset;
        if (IsMoveAxis(m_dragPart)) {
            // 消失点の近くでは、最も近い点が遠くへ飛ぶので動かさない
            if (ray->GetDirection().Cross(axis).Length() < kMinDragSine) {
                return std::nullopt;
            }
            const std::optional<float> lineParameter = ray->TryGetClosestLineParameter(m_dragOrigin, axis);
            if (!lineParameter.has_value()) {
                return std::nullopt;
            }
            const float delta = *lineParameter - m_dragStartLineParameter;
            offset = axis * (pointer.m_isCtrlDown ? Snap(delta, m_snap.m_moveMeters) : delta);
        }
        else {
            // 地平線の近くでは、交わりが遠くへ飛ぶので動かさない
            if (std::fabs(ray->GetDirection().Dot(axis)) < kMinDragSine) {
                return std::nullopt;
            }
            const std::optional<float> distance = ray->TryIntersectPlane(m_dragOrigin, axis);
            if (!distance.has_value()) {
                return std::nullopt; // 交わりが後ろ
            }
            Vector3 delta = ray->GetPoint(*distance) - m_dragStartPlanePoint;
            if (pointer.m_isCtrlDown) {
                // 面の 2 軸のそれぞれで刻む（2 軸は直交する長さ 1 の向き）
                const Vector3& a = axes[(index + 1) % 3];
                const Vector3& b = axes[(index + 2) % 3];
                delta = a * Snap(delta.Dot(a), m_snap.m_moveMeters) + b * Snap(delta.Dot(b), m_snap.m_moveMeters);
            }
            offset = delta;
        }
        // 物は、掴んだときの位置から同じだけ動かす（Center でも、中心と物の原点の差を保つ。8c-2c）
        const Vector3 position = m_dragStartPosition + offset;
        // ギズモ（掴んだときのギズモの中心から同じだけ動く。Pivot では物の位置と同じ）が、カメラの後ろ（近い面以下）と、見えない遠く（遠い面以上）へ行く動きはしない
        // （Center では、物の原点がカメラの後ろか遠い面の外にあっても、ギズモが見えていれば動かせ、ドラッグの途中でギズモが消えない。8c-2c）
        const DepthRange range = GetDepthRange(m_dragProjection);
        const std::optional<ScreenPoint> projected = TryProjectToScreen(m_dragOrigin + offset, m_dragScreenSize, m_dragView, m_dragProjection);
        if (!IsFinite(position) || !projected.has_value() || projected->m_depth <= range.m_nearDepth || projected->m_depth >= range.m_farDepth) {
            return std::nullopt;
        }
        return position;
    }

    void TransformGizmo::UpdateDragAngle(const GizmoPointer& pointer) {
        if (!pointer.m_isPositionValid) {
            return;
        }
        if (m_isTangentDrag) {
            // 掴んだ所の接線の向きのカーソルの動き。輪の半径（100 px）の分で 1 ラジアン
            const float angle = (pointer.m_position - m_dragStartPointer).Dot(m_dragTangent) / kAxisPixels;
            if (std::isfinite(angle)) {
                m_dragAngle = angle;
            }
            return;
        }
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, m_dragScreenSize, m_dragView, m_dragProjection);
        if (!ray.has_value()) {
            return;
        }
        const Vector3 axis = RotateAxes(m_dragAxesRotation)[GetAxisIndex(m_dragPart)];
        // 真横に近づいたフレームと、交わりが後ろのフレームは、角を変えない
        if (std::fabs(ray->GetDirection().Dot(axis)) < kMinDragSine) {
            return;
        }
        const std::optional<float> distance = ray->TryIntersectPlane(m_dragOrigin, axis);
        if (!distance.has_value()) {
            return;
        }
        Vector3 direction = ray->GetPoint(*distance) - m_dragOrigin;
        direction = direction - axis * direction.Dot(axis);
        const float length = direction.Length();
        if (!(length > Math::kEpsilon)) {
            return; // 中心の上
        }
        direction = direction / length;
        // 前のフレームの向きからの符号付きの角を積み上げる（±180 度で折り返さず、1 周を越えて回せる）
        const float delta = std::atan2(m_dragPreviousDirection.Cross(direction).Dot(axis), m_dragPreviousDirection.Dot(direction));
        if (!std::isfinite(delta)) {
            return;
        }
        m_dragAngle += delta;
        m_dragPreviousDirection = direction;
    }

    void TransformGizmo::ApplyDragRotation(Transform& transform, bool shouldSnap) {
        const float applied = shouldSnap ? Snap(m_dragAngle, Math::ToRadians(m_snap.m_rotateDegrees)) : m_dragAngle;
        const Vector3 axis = RotateAxes(m_dragAxesRotation)[GetAxisIndex(m_dragPart)];
        // 掴んだときのワールドの回転の後に、軸（ワールドの向き）の周りの回転を足す（q1 * q2 は「q1 の後に q2」）
        const Quaternion rotation = (m_dragStartRotation * Quaternion::FromAxisAngle(axis, applied)).Normalized();
        if (!std::isfinite(rotation.x) || !std::isfinite(rotation.y) || !std::isfinite(rotation.z) || !std::isfinite(rotation.w)) {
            return;
        }
        m_dragAppliedAngle = applied;
        transform.SetWorldRotation(rotation);
        // Center（8c-2c）: 物の位置も、掴んだときの中心の周りに同じだけ回す（位置を書けない物は向きだけ。中心の上の物は位置が変わらない）
        if (m_dragPivotMode == GizmoPivotMode::Center && transform.CanSetWorldPosition()) {
            const Vector3 position = RotateAroundPivot(m_dragStartPosition, m_dragOrigin, axis, applied);
            if (IsFinite(position) && transform.TrySetWorldPosition(position)) {
                m_hasDragWrittenPosition = true;
            }
        }
    }

    std::optional<float> TransformGizmo::TryGetDraggedScaleFactor(const GizmoPointer& pointer) const {
        if (!pointer.m_isPositionValid) {
            return std::nullopt;
        }
        if (m_dragPart == GizmoPart::ScaleUniform) {
            const float factor = 1.0f + (pointer.m_position.x - m_dragStartPointer.x) * kUniformFactorPerPixel;
            return std::isfinite(factor) ? std::optional<float>(factor) : std::nullopt;
        }
        const std::optional<Ray> ray = Ray::TryFromScreenPoint(pointer.m_position, m_dragScreenSize, m_dragView, m_dragProjection);
        if (!ray.has_value()) {
            return std::nullopt;
        }
        const Vector3 axis = RotateAxes(m_dragAxesRotation)[GetAxisIndex(m_dragPart)];
        // 消失点の近くでは、最も近い点が遠くへ飛ぶので変えない
        if (ray->GetDirection().Cross(axis).Length() < kMinDragSine) {
            return std::nullopt;
        }
        const std::optional<float> lineParameter = ray->TryGetClosestLineParameter(m_dragOrigin, axis);
        if (!lineParameter.has_value()) {
            return std::nullopt;
        }
        const float factor = *lineParameter / m_dragStartLineParameter;
        return std::isfinite(factor) ? std::optional<float>(factor) : std::nullopt;
    }

    void TransformGizmo::ApplyDragScale(Transform& transform, bool shouldSnap) {
        float factor = shouldSnap ? Snap(m_dragRawScaleFactor, m_snap.m_scaleFactor) : m_dragRawScaleFactor;
        factor = std::max(factor, kMinScaleFactor);
        // 掴んだときのローカルの大きさに掛ける（0 の成分は 0 のまま。負の成分は符号を保つ）
        Vector3 scale = m_dragStartScale;
        if (m_dragPart == GizmoPart::ScaleUniform) {
            scale = scale * factor;
        }
        else {
            switch (GetAxisIndex(m_dragPart)) {
            case 0:
                scale.x *= factor;
                break;
            case 1:
                scale.y *= factor;
                break;
            default:
                scale.z *= factor;
                break;
            }
        }
        if (!IsFinite(scale)) {
            return;
        }
        m_dragScaleFactor = factor;
        transform.SetLocalScale(scale);
    }

    void TransformGizmo::Show(const GameObject& target, const RenderView& view, const Vector2& screenSize, const Vector2& screenOrigin, const GizmoPointer& pointer) const {
        if (!view.m_hasCamera) {
            return;
        }
        const Transform& transform = target.GetTransform();
        const GizmoOperation operation = IsDragging() ? m_dragOperation : m_operation;
        const Quaternion axesRotation = IsDragging() ? m_dragAxesRotation : GetAxesRotation(transform, operation, m_space);
        // ギズモを置く所。ドラッグの間は掴んだときの中心（移動は、物と一緒に動かす。8c-2c）
        const Vector3 origin = !IsDragging() ? FindGizmoOrigin(target, m_pivotMode)
                                             : (m_dragOperation == GizmoOperation::Move ? m_dragOrigin + (transform.GetWorldPosition() - m_dragStartPosition) : m_dragOrigin);
        const std::optional<GizmoLayout> layout = TryBuildLayout(origin, view, screenSize, axesRotation);
        if (!layout.has_value()) {
            return;
        }
        // 当たりの色は、掴み始めと同じ条件のときだけ付ける（ドラッグの間は、掴んでいる取っ手を当たりの色で描く）
        GizmoPart hovered = GizmoPart::None;
        if (!IsDragging() && pointer.m_isPositionValid && !pointer.m_isOverImGui && !pointer.m_isAltDown && !pointer.m_isLeftDown && !pointer.m_isOtherButtonDown) {
            hovered = PickPart(*layout, pointer.m_position, operation);
        }
        const GizmoPart active = IsDragging() ? m_dragPart : hovered;
        // 呼ぶ側が Begin した窓（ギズモを出す窓。Scene の窓か Game の窓。8c-2）の描画リストに、画面の左上を原点にして積む（8c-1。ShowRotation と ShowScale も同じ描画リストに積む）
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        const GizmoDrawScope drawScope(drawList, screenOrigin, screenSize);
        switch (operation) {
        case GizmoOperation::Move:
            break;
        case GizmoOperation::Rotate:
            ShowRotation(*layout, origin, view, screenSize, active);
            return;
        case GizmoOperation::Scale:
            ShowScale(*layout, origin, view, screenSize, active);
            return;
        }
        // 面は奥から描く（重なった所では、上に描いた手前の面に当てる。PickPart と同じ順）
        for (const std::size_t i : GetPlaneDrawOrder(*layout)) {
            const GizmoPart part = ToPart(GizmoPart::PlaneYZ, i);
            // ドラッグの間は掴んだ取っ手だけを描く（掴んだときに出していたので、隠す閾値は見ない）
            const bool shouldDraw = IsDragging() ? (m_dragPart == part && layout->m_hasPlaneCorners[i]) : layout->m_isPlaneVisible[i];
            if (!shouldDraw) {
                continue;
            }
            // 塗りは時計回りで積む（見る向きで画面の回る向きが変わるので、符号付きの面積が負なら逆の順にする）
            const std::array<Vector2, 4>& planeCorners = layout->m_planeCorners[i];
            float signedArea = 0.0f;
            for (std::size_t j = 0; j < planeCorners.size(); ++j) {
                signedArea += Cross(planeCorners[j], planeCorners[(j + 1) % planeCorners.size()]);
            }
            std::array<ImVec2, 4> corners{};
            for (std::size_t j = 0; j < corners.size(); ++j) {
                corners[j] = ToImVec2(planeCorners[signedArea >= 0.0f ? j : corners.size() - 1 - j]);
            }
            const Vector4& color = part == active ? kActiveColor : kAxisColors[i];
            drawList.AddConvexPolyFilled(corners.data(), static_cast<int>(corners.size()), ToImColor(color, kPlaneFillAlpha));
            drawList.AddPolyline(corners.data(), static_cast<int>(corners.size()), ToImColor(kAxisColors[i], 1.0f), kPlaneOutlineThickness, ImDrawFlags_Closed);
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const GizmoPart part = ToPart(GizmoPart::AxisX, i);
            const bool shouldDraw = IsDragging() ? (m_dragPart == part && layout->m_hasAxisPoints[i]) : layout->m_isAxisVisible[i];
            if (!shouldDraw) {
                continue;
            }
            const Vector4& color = part == active ? kActiveColor : kAxisColors[i];
            AddArrow(drawList, layout->m_axisStarts[i], layout->m_axisEnds[i], ToImColor(color, 1.0f));
        }
    }

    void TransformGizmo::ShowRotation(const GizmoLayout& layout, const Vector3& origin, const RenderView& view, const Vector2& screenSize, GizmoPart active) const {
        ImDrawList& drawList = *ImGui::GetWindowDrawList(); // Show が切り抜きと原点を積んだ、ギズモを出す窓の描画リスト
        for (std::size_t i = 0; i < 3; ++i) {
            const GizmoPart part = ToPart(GizmoPart::RingX, i);
            // ドラッグの間は掴んだ輪だけを描く
            if ((IsDragging() && m_dragPart != part) || !layout.m_hasRingPoints[i]) {
                continue;
            }
            const ImU32 color = ToImColor(part == active ? kActiveColor : kAxisColors[i], 1.0f);
            // カメラに向いた側の辺（両端が向いた側）だけを描く（PickPart と同じ辺）
            const auto& points = layout.m_ringPoints[i];
            const auto& isFront = layout.m_isRingPointFront[i];
            for (std::size_t j = 0; j < kGizmoRingPointCount; ++j) {
                const std::size_t next = (j + 1) % kGizmoRingPointCount;
                if (isFront[j] && isFront[next]) {
                    drawList.AddLine(ToImVec2(points[j]), ToImVec2(points[next]), color, kLineThickness);
                }
            }
        }
        if (!IsDragging()) {
            return;
        }
        // 回した角度の扇: 輪の上の掴んだ所から、回した角の所まで（1 周を越えたら全周）。軸は掴んだときの向き（layout は掴んだときの軸で作ってある）
        const std::size_t index = GetAxisIndex(m_dragPart);
        const float angle = std::clamp(m_dragAppliedAngle, -2.0f * Math::kPi, 2.0f * Math::kPi);
        const float stepAngle = 2.0f * Math::kPi / static_cast<float>(kGizmoRingPointCount);
        const int steps = std::max(1, static_cast<int>(std::ceil(std::fabs(angle) / stepAngle)));
        const auto project = [&](float ringAngle) -> std::optional<Vector2> {
            const std::optional<ScreenPoint> point = TryProjectToScreen(origin + GetRingDirection(layout.m_axes, index, ringAngle) * layout.m_worldLength, screenSize, view.m_view,
                view.m_projection);
            if (!point.has_value() || point->m_depth <= layout.m_nearDepth) {
                return std::nullopt;
            }
            return point->m_position;
        };
        const ImU32 fillColor = ToImColor(kActiveColor, kPlaneFillAlpha);
        // 扇は細い三角を並べて塗るので、三角ごとの縁のぼかしを切る（隣の三角と分け合う辺に、放射状の淡い筋が出ないように）
        const ImDrawListFlags savedFlags = drawList.Flags;
        drawList.Flags &= ~ImDrawListFlags_AntiAliasedFill;
        std::optional<Vector2> previous = project(m_dragRingStartAngle);
        for (int k = 1; k <= steps; ++k) {
            const std::optional<Vector2> current = project(m_dragRingStartAngle + angle * static_cast<float>(k) / static_cast<float>(steps));
            if (previous.has_value() && current.has_value()) {
                AddClockwiseTriangle(drawList, layout.m_center, *previous, *current, fillColor);
            }
            previous = current;
        }
        drawList.Flags = savedFlags;
        const ImU32 guideColor = ToImColor(kActiveColor, 1.0f);
        if (const std::optional<Vector2> startPoint = project(m_dragRingStartAngle)) {
            drawList.AddLine(ToImVec2(layout.m_center), ToImVec2(*startPoint), guideColor, kGuideThickness);
        }
        // 終わりの線は、1 周を越えても今の角の所に引く（扇は全周で止める）
        if (const std::optional<Vector2> endPoint = project(m_dragRingStartAngle + m_dragAppliedAngle)) {
            drawList.AddLine(ToImVec2(layout.m_center), ToImVec2(*endPoint), guideColor, kGuideThickness);
        }
    }

    void TransformGizmo::ShowScale(const GizmoLayout& layout, const Vector3& origin, const RenderView& view, const Vector2& screenSize, GizmoPart active) const {
        ImDrawList& drawList = *ImGui::GetWindowDrawList(); // Show が切り抜きと原点を積んだ、ギズモを出す窓の描画リスト
        const bool isUniformActive = active == GizmoPart::ScaleUniform;
        for (std::size_t i = 0; i < 3; ++i) {
            const GizmoPart part = ToPart(GizmoPart::ScaleX, i);
            const bool isDragged = IsDragging() && (m_dragPart == part || m_dragPart == GizmoPart::ScaleUniform);
            // ドラッグの間は掴んだ軸（一様なら、出している軸）だけを描く。1 軸は掴んだときに出していたので、隠す閾値は見ない。
            // 一様は軸の見え方によらず掴めるので、視線に近くて出していない軸は、ドラッグの間も出さない
            const bool isShownWhileDragging = m_dragPart == GizmoPart::ScaleUniform ? layout.m_isAxisVisible[i] : layout.m_hasAxisPoints[i];
            const bool shouldDraw = IsDragging() ? (isDragged && isShownWhileDragging) : layout.m_isAxisVisible[i];
            if (!shouldDraw) {
                continue;
            }
            const ImU32 color = ToImColor(part == active || isUniformActive ? kActiveColor : kAxisColors[i], 1.0f);
            if (!isDragged) {
                drawList.AddLine(ToImVec2(layout.m_axisStarts[i]), ToImVec2(layout.m_axisEnds[i]), color, kLineThickness);
                drawList.AddCircleFilled(ToImVec2(layout.m_axisEnds[i]), kScaleEndRadiusPixels, color);
                continue;
            }
            // ドラッグの間: 元の長さの灰色の線と丸を残し、倍率の長さの線と丸を重ねる
            const ImU32 originalColor = ToImColor(kScaleOriginalColor, kScaleOriginalColor.w);
            drawList.AddLine(ToImVec2(layout.m_axisStarts[i]), ToImVec2(layout.m_axisEnds[i]), originalColor, kLineThickness);
            drawList.AddCircleFilled(ToImVec2(layout.m_axisEnds[i]), kScaleEndRadiusPixels, originalColor);
            const std::optional<ScreenPoint> scaledEnd = TryProjectToScreen(origin + layout.m_axes[i] * (layout.m_worldLength * m_dragScaleFactor), screenSize, view.m_view,
                view.m_projection);
            if (scaledEnd.has_value() && scaledEnd->m_depth > layout.m_nearDepth) {
                drawList.AddLine(ToImVec2(layout.m_axisStarts[i]), ToImVec2(scaledEnd->m_position), color, kLineThickness);
                drawList.AddCircleFilled(ToImVec2(scaledEnd->m_position), kScaleEndRadiusPixels, color);
            }
        }
        drawList.AddCircleFilled(ToImVec2(layout.m_center), kScaleCenterRadiusPixels, ToImColor(isUniformActive ? kActiveColor : kScaleCenterColor, 1.0f));
    }

    void TransformGizmo::CancelDrag() {
        m_target = {};
        m_dragPart = GizmoPart::None;
    }

    void TransformGizmo::SetSnapValues(const GizmoSnapValues& values) {
        // 範囲の外は範囲に収め、有限でない値はその量だけ前のまま（欄に打った値をそのまま渡してよい）
        const auto clampOrKeep = [](float value, float current, float minValue, float maxValue) { return std::isfinite(value) ? std::clamp(value, minValue, maxValue) : current; };
        m_snap.m_moveMeters = clampOrKeep(values.m_moveMeters, m_snap.m_moveMeters, GizmoSnapValues::kMinMoveMeters, GizmoSnapValues::kMaxMoveMeters);
        m_snap.m_rotateDegrees = clampOrKeep(values.m_rotateDegrees, m_snap.m_rotateDegrees, GizmoSnapValues::kMinRotateDegrees, GizmoSnapValues::kMaxRotateDegrees);
        m_snap.m_scaleFactor = clampOrKeep(values.m_scaleFactor, m_snap.m_scaleFactor, GizmoSnapValues::kMinScaleFactor, GizmoSnapValues::kMaxScaleFactor);
    }

    Vector3 TransformGizmo::FindGizmoOrigin(const GameObject& target, GizmoPivotMode mode) {
        if (mode == GizmoPivotMode::Center) {
            if (const std::optional<Vector3> center = TryComputeMeshWorldCenter(target)) {
                return *center;
            }
        }
        return target.GetTransform().GetWorldPosition();
    }

    Vector3 TransformGizmo::RotateAroundPivot(const Vector3& position, const Vector3& pivot, const Vector3& axis, float angle) {
        return pivot + Quaternion::FromAxisAngle(axis, angle).Rotate(position - pivot);
    }

    GizmoPointer TransformGizmo::ReadPointerFromImGui(const Vector2& screenOrigin, bool isOverImGui) {
        const ImGuiIO& io = ImGui::GetIO();
        GizmoPointer pointer;
        pointer.m_isPositionValid = ImGui::IsMousePosValid(&io.MousePos);
        // 位置は画面（ギズモを出す窓の絵）の左上からの画素（io.MousePos は ImGui の座標。8c-1）
        pointer.m_position = Vector2(io.MousePos.x - screenOrigin.x, io.MousePos.y - screenOrigin.y);
        pointer.m_isLeftPressed = io.MouseClicked[0];
        pointer.m_isLeftDown = io.MouseDown[0];
        pointer.m_isOtherButtonDown = io.MouseDown[1] || io.MouseDown[2] || io.MouseDown[3] || io.MouseDown[4];
        pointer.m_isAltDown = io.KeyAlt;
        pointer.m_isCtrlDown = io.KeyCtrl;
        // ImGui の上か（ギズモを出す窓の絵の上を除く）は、呼ぶ側が決める（Game の窓は DebugImGuiSystem::IsCapturingMouse、Scene の窓は IsMouseOverImGuiOutsideSceneView。8c-2。
        // io.WantCaptureMouse は絵を出す窓の上でも true で、
        // 絵の上で押すと窓を動かす ID が立って IsAnyItemActive も true になるため。8c-1）
        pointer.m_isOverImGui = isOverImGui;
        return pointer;
    }

    std::optional<GizmoLayout> TransformGizmo::TryBuildLayout(const Vector3& origin, const RenderView& view, const Vector2& screenSize, const Quaternion& axesRotation) {
        GizmoLayout layout;
        layout.m_axes = RotateAxes(axesRotation);
        if (!IsFinite(layout.m_axes[0]) || !IsFinite(layout.m_axes[1]) || !IsFinite(layout.m_axes[2])) {
            return std::nullopt;
        }
        const DepthRange range = GetDepthRange(view.m_projection);
        layout.m_nearDepth = range.m_nearDepth;
        layout.m_farDepth = range.m_farDepth;
        const std::optional<ScreenPoint> center = TryProjectToScreen(origin, screenSize, view.m_view, view.m_projection);
        if (!center.has_value() || center->m_depth <= layout.m_nearDepth) {
            return std::nullopt;
        }
        const std::optional<float> lengthPerPixel = TryGetWorldLengthPerPixel(center->m_depth, view.m_projection, screenSize.y);
        if (!lengthPerPixel.has_value()) {
            return std::nullopt;
        }
        layout.m_center = center->m_position;
        layout.m_depth = center->m_depth;
        layout.m_worldLength = *lengthPerPixel * kAxisPixels;
        const std::array<Vector3, 3>& axes = layout.m_axes;

        // 写せないか、近い面以下の点は使わない
        const auto project = [&](const Vector3& point) -> std::optional<Vector2> {
            const std::optional<ScreenPoint> projected = TryProjectToScreen(point, screenSize, view.m_view, view.m_projection);
            if (!projected.has_value() || projected->m_depth <= layout.m_nearDepth) {
                return std::nullopt;
            }
            return projected->m_position;
        };
        std::array<std::optional<Vector2>, 3> fullEnds;
        for (std::size_t i = 0; i < 3; ++i) {
            fullEnds[i] = project(origin + axes[i] * layout.m_worldLength);
            const std::optional<Vector2> start = project(origin + axes[i] * (layout.m_worldLength * kAxisStartRatio));
            if (!fullEnds[i].has_value() || !start.has_value()) {
                continue;
            }
            layout.m_axisStarts[i] = *start;
            layout.m_axisEnds[i] = *fullEnds[i];
            layout.m_hasAxisPoints[i] = true;
            layout.m_isAxisVisible[i] = (*fullEnds[i] - layout.m_center).Length() > kAxisVisibleRatio * kAxisPixels;
        }
        // 面 i の 2 軸は (i + 1) % 3 と (i + 2) % 3（YZ、ZX、XY）。4 隅の順は（内、外の縦、外、外の横）
        constexpr std::array<std::array<float, 2>, 4> kQuad = { { { kPlaneMin, kPlaneMin }, { kPlaneMin, kPlaneMax }, { kPlaneMax, kPlaneMax }, { kPlaneMax, kPlaneMin } } };
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t a = (i + 1) % 3;
            const std::size_t b = (i + 2) % 3;
            bool hasCorners = true;
            for (std::size_t j = 0; j < kQuad.size() && hasCorners; ++j) {
                const Vector3 corner = origin + (axes[a] * kQuad[j][0] + axes[b] * kQuad[j][1]) * layout.m_worldLength;
                const std::optional<Vector2> projected = project(corner);
                hasCorners = projected.has_value();
                if (hasCorners) {
                    layout.m_planeCorners[i][j] = *projected;
                }
            }
            layout.m_hasPlaneCorners[i] = hasCorners;
            if (!hasCorners) {
                continue;
            }
            // 四角の中心（4 隅がカメラの前にあるので、中心も前にある）
            constexpr float kPlaneMiddle = (kPlaneMin + kPlaneMax) * 0.5f;
            const Vector3 middle = origin + (axes[a] + axes[b]) * (kPlaneMiddle * layout.m_worldLength);
            const std::optional<ScreenPoint> projectedMiddle = TryProjectToScreen(middle, screenSize, view.m_view, view.m_projection);
            layout.m_planeDepths[i] = projectedMiddle.has_value() ? projectedMiddle->m_depth : layout.m_depth;
            if (fullEnds[a].has_value() && fullEnds[b].has_value()) {
                const float area = std::fabs(Cross(*fullEnds[a] - layout.m_center, *fullEnds[b] - layout.m_center));
                layout.m_isPlaneVisible[i] = area > kPlaneVisibleRatio * kAxisPixels * kAxisPixels;
            }
        }
        // 回転の輪: 半径は軸の全長。カメラに向いた側は、中心からの向きとカメラへの向きの内積で決める（軸が物からカメラへの向きにそろう輪は、どの点も
        // 0 に近いので全周が出る。画面の端の物では、画面で円に見える輪でも、物からカメラへの向きが輪の平面から傾くので、外側が欠ける）
        const Vector3 toCamera = view.m_position - origin;
        const float toCameraLength = toCamera.Length();
        const Vector3 cameraDirection = toCameraLength > Math::kEpsilon ? toCamera / toCameraLength : Vector3::Zero();
        for (std::size_t i = 0; i < 3; ++i) {
            bool hasPoints = true;
            for (std::size_t j = 0; j < kGizmoRingPointCount && hasPoints; ++j) {
                const float angle = 2.0f * Math::kPi * static_cast<float>(j) / static_cast<float>(kGizmoRingPointCount);
                const Vector3 direction = GetRingDirection(axes, i, angle);
                const std::optional<Vector2> projected = project(origin + direction * layout.m_worldLength);
                hasPoints = projected.has_value();
                if (hasPoints) {
                    layout.m_ringPoints[i][j] = *projected;
                    layout.m_isRingPointFront[i][j] = direction.Dot(cameraDirection) >= -kRingFrontTolerance;
                }
            }
            layout.m_hasRingPoints[i] = hasPoints;
        }
        return layout;
    }

    GizmoPart TransformGizmo::PickPart(const GizmoLayout& layout, const Vector2& point, GizmoOperation operation) {
        switch (operation) {
        case GizmoOperation::Move:
            break;
        case GizmoOperation::Rotate: {
            // 輪: カメラに向いた側の辺から 8 px 未満の、最も近い輪
            GizmoPart best = GizmoPart::None;
            float bestDistance = kRingGrabPixels;
            for (std::size_t i = 0; i < 3; ++i) {
                const std::optional<RingHit> hit = TryGetClosestRingPoint(layout, i, point);
                if (hit.has_value() && hit->m_distance < bestDistance) {
                    bestDistance = hit->m_distance;
                    best = ToPart(GizmoPart::RingX, i);
                }
            }
            return best;
        }
        case GizmoOperation::Scale: {
            // 大きさ: 中心の近くは一様。その外は移動の軸と同じ当たり
            if ((point - layout.m_center).Length() < kUniformGrabPixels) {
                return GizmoPart::ScaleUniform;
            }
            const std::optional<std::size_t> axis = TryPickAxisIndex(layout, point);
            return axis.has_value() ? ToPart(GizmoPart::ScaleX, *axis) : GizmoPart::None;
        }
        }
        // 移動の軸が先（中心の近くは、軸の線分の外なので当たらない）
        if (const std::optional<std::size_t> axis = TryPickAxisIndex(layout, point)) {
            return ToPart(GizmoPart::AxisX, *axis);
        }
        // 面: 画面に写した四角の中（4 隅がカメラの前にある凸の四角なので、ワールドの四角の中かと同じ）。重なった所では、上に描く手前の面から
        const std::array<std::size_t, 3> order = GetPlaneDrawOrder(layout);
        for (auto it = order.rbegin(); it != order.rend(); ++it) {
            if (layout.m_isPlaneVisible[*it] && IsInsideConvexQuad(layout.m_planeCorners[*it], point)) {
                return ToPart(GizmoPart::PlaneYZ, *it);
            }
        }
        return GizmoPart::None;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
