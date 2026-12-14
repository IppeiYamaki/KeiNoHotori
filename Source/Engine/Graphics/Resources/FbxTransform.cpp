#include "Engine/Graphics/Resources/FbxTransform.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Engine {
    namespace {
        constexpr double kDegreesToRadians = std::numbers::pi / 180.0;

        /// @brief 回す順ごとの、軸の番号の並び（先に回す軸から。FbxRotationOrder の順）。
        constexpr std::array<std::array<std::uint8_t, 3>, 6> kRotationAxes = { { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 2, 0 }, { 1, 0, 2 }, { 2, 0, 1 }, { 2, 1, 0 } } };

        /// @brief 1 つの軸の周りの回転（行ベクトルの形。DirectXMath の XMMatrixRotationX / Y / Z と同じ並び）。
        [[nodiscard]] FbxMatrix MakeAxisRotation(std::size_t axis, double degrees) {
            const double radians = degrees * kDegreesToRadians;
            const double c = std::cos(radians);
            const double s = std::sin(radians);
            FbxMatrix matrix;
            if (axis == 0) {
                matrix.Set(1, 1, c);
                matrix.Set(1, 2, s);
                matrix.Set(2, 1, -s);
                matrix.Set(2, 2, c);
            }
            else if (axis == 1) {
                matrix.Set(0, 0, c);
                matrix.Set(0, 2, -s);
                matrix.Set(2, 0, s);
                matrix.Set(2, 2, c);
            }
            else {
                matrix.Set(0, 0, c);
                matrix.Set(0, 1, s);
                matrix.Set(1, 0, -s);
                matrix.Set(1, 1, c);
            }
            return matrix;
        }

        [[nodiscard]] FbxVector3 Negate(const FbxVector3& value) { return { -value.x, -value.y, -value.z }; }

        [[nodiscard]] double GetComponent(const FbxVector3& value, std::size_t axis) {
            if (axis == 0) {
                return value.x;
            }
            return axis == 1 ? value.y : value.z;
        }

        [[nodiscard]] double Dot(const FbxVector3& a, const FbxVector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

        [[nodiscard]] FbxVector3 Cross(const FbxVector3& a, const FbxVector3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

        [[nodiscard]] FbxVector3 GetRow(const FbxMatrix& matrix, std::size_t row) { return { matrix.Get(row, 0), matrix.Get(row, 1), matrix.Get(row, 2) }; }

        /// @brief 3×3（行優先の 9 個）の行列式。
        [[nodiscard]] double ComputeDeterminant3(double a, double b, double c, double d, double e, double f, double g, double h, double i) {
            return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
        }

        /// @brief 軸の符号の値（負なら -1、ほかは +1）。
        [[nodiscard]] double GetSign(std::int64_t value) { return value < 0 ? -1.0 : 1.0; }
    } // namespace

    FbxMatrix FbxMatrix::operator*(const FbxMatrix& rhs) const {
        FbxMatrix result;
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t column = 0; column < 4; ++column) {
                double sum = 0.0;
                for (std::size_t k = 0; k < 4; ++k) {
                    sum += Get(row, k) * rhs.Get(k, column);
                }
                result.Set(row, column, sum);
            }
        }
        return result;
    }

    FbxMatrix FbxMatrix::Translation(const FbxVector3& translation) {
        FbxMatrix matrix;
        matrix.Set(3, 0, translation.x);
        matrix.Set(3, 1, translation.y);
        matrix.Set(3, 2, translation.z);
        return matrix;
    }

    FbxMatrix FbxMatrix::Scaling(const FbxVector3& scale) {
        FbxMatrix matrix;
        matrix.Set(0, 0, scale.x);
        matrix.Set(1, 1, scale.y);
        matrix.Set(2, 2, scale.z);
        return matrix;
    }

    FbxMatrix FbxMatrix::RotationEuler(const FbxVector3& degrees, FbxRotationOrder order) {
        // 先に回す軸の行列を左に置く（行ベクトルは、左の行列から順に掛かる）
        FbxMatrix matrix;
        for (const std::uint8_t axis : kRotationAxes[static_cast<std::size_t>(order)]) {
            matrix = matrix * MakeAxisRotation(axis, GetComponent(degrees, axis));
        }
        return matrix;
    }

    FbxMatrix FbxMatrix::FromFile(std::span<const double> values) {
        FbxMatrix matrix;
        if (values.size() == matrix.m_elements.size()) {
            std::copy(values.begin(), values.end(), matrix.m_elements.begin());
        }
        return matrix;
    }

    double FbxMatrix::GetDeterminant3() const {
        return ComputeDeterminant3(Get(0, 0), Get(0, 1), Get(0, 2), Get(1, 0), Get(1, 1), Get(1, 2), Get(2, 0), Get(2, 1), Get(2, 2));
    }

    FbxMatrix FbxMatrix::Inverse(bool* outIsInvertible) const {
        const double a = Get(0, 0);
        const double b = Get(0, 1);
        const double c = Get(0, 2);
        const double d = Get(1, 0);
        const double e = Get(1, 1);
        const double f = Get(1, 2);
        const double g = Get(2, 0);
        const double h = Get(2, 1);
        const double i = Get(2, 2);
        const double determinant = ComputeDeterminant3(a, b, c, d, e, f, g, h, i);
        const double inverseDeterminant = determinant != 0.0 ? 1.0 / determinant : 0.0;
        const bool isInvertible = determinant != 0.0 && std::isfinite(determinant) && std::isfinite(inverseDeterminant) && IsFinite();
        if (outIsInvertible != nullptr) {
            *outIsInvertible = isInvertible;
        }
        FbxMatrix result;
        if (!isInvertible) {
            return result;
        }
        // 左上の 3×3 の逆（余因子の行列の転置 ÷ 行列式）
        result.Set(0, 0, (e * i - f * h) * inverseDeterminant);
        result.Set(0, 1, (c * h - b * i) * inverseDeterminant);
        result.Set(0, 2, (b * f - c * e) * inverseDeterminant);
        result.Set(1, 0, (f * g - d * i) * inverseDeterminant);
        result.Set(1, 1, (a * i - c * g) * inverseDeterminant);
        result.Set(1, 2, (c * d - a * f) * inverseDeterminant);
        result.Set(2, 0, (d * h - e * g) * inverseDeterminant);
        result.Set(2, 1, (b * g - a * h) * inverseDeterminant);
        result.Set(2, 2, (a * e - b * d) * inverseDeterminant);
        // 平行移動: p' = p L + t の逆は p = p' L⁻¹ - t L⁻¹
        const FbxVector3 translation = result.TransformDirection(GetTranslation());
        result.Set(3, 0, -translation.x);
        result.Set(3, 1, -translation.y);
        result.Set(3, 2, -translation.z);
        return result;
    }

    FbxVector3 FbxMatrix::TransformPoint(const FbxVector3& point) const {
        const FbxVector3 rotated = TransformDirection(point);
        return { rotated.x + Get(3, 0), rotated.y + Get(3, 1), rotated.z + Get(3, 2) };
    }

    FbxVector3 FbxMatrix::TransformDirection(const FbxVector3& direction) const {
        return {
            direction.x * Get(0, 0) + direction.y * Get(1, 0) + direction.z * Get(2, 0),
            direction.x * Get(0, 1) + direction.y * Get(1, 1) + direction.z * Get(2, 1),
            direction.x * Get(0, 2) + direction.y * Get(1, 2) + direction.z * Get(2, 2),
        };
    }

    double FbxMatrix::GetAverageScale() const {
        double sum = 0.0;
        for (std::size_t row = 0; row < 3; ++row) {
            const FbxVector3 axis = GetRow(*this, row);
            sum += std::sqrt(Dot(axis, axis));
        }
        return sum / 3.0;
    }

    bool FbxMatrix::IsUniformScaleRotation(double tolerance) const {
        const std::array<FbxVector3, 3> rows = { GetRow(*this, 0), GetRow(*this, 1), GetRow(*this, 2) };
        const std::array<double, 3> lengths = { std::sqrt(Dot(rows[0], rows[0])), std::sqrt(Dot(rows[1], rows[1])), std::sqrt(Dot(rows[2], rows[2])) };
        const double mean = (lengths[0] + lengths[1] + lengths[2]) / 3.0;
        if (!(mean > 0.0) || !std::isfinite(mean) || !(GetDeterminant3() > 0.0)) {
            return false;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            if (std::abs(lengths[i] - mean) > tolerance * mean) {
                return false;
            }
            const std::size_t next = (i + 1) % 3;
            if (std::abs(Dot(rows[i], rows[next])) > tolerance * lengths[i] * lengths[next]) {
                return false;
            }
        }
        return true;
    }

    bool FbxMatrix::IsFinite() const {
        return std::all_of(m_elements.begin(), m_elements.end(), [](double value) { return std::isfinite(value); });
    }

    FbxMatrix FbxNodeTransform::ComputeLocalMatrix(const FbxVector3& translation, const FbxVector3& rotation, const FbxVector3& scaling) const {
        // FBX の文書の式（列ベクトル）T × Roff × Rp × Rpre × R × Rpost⁻¹ × Rp⁻¹ × Soff × Sp × S × Sp⁻¹ を、行ベクトルの順（右の行列から）で掛ける
        FbxMatrix matrix = FbxMatrix::Translation(Negate(m_scalingPivot));
        matrix = matrix * FbxMatrix::Scaling(scaling);
        matrix = matrix * FbxMatrix::Translation(m_scalingPivot);
        matrix = matrix * FbxMatrix::Translation(m_scalingOffset);
        matrix = matrix * FbxMatrix::Translation(Negate(m_rotationPivot));
        matrix = matrix * FbxMatrix::RotationEuler(m_postRotation, FbxRotationOrder::Xyz).Inverse();
        matrix = matrix * FbxMatrix::RotationEuler(rotation, m_rotationOrder);
        matrix = matrix * FbxMatrix::RotationEuler(m_preRotation, FbxRotationOrder::Xyz);
        matrix = matrix * FbxMatrix::Translation(m_rotationPivot);
        matrix = matrix * FbxMatrix::Translation(m_rotationOffset);
        matrix = matrix * FbxMatrix::Translation(translation);
        return matrix;
    }

    FbxNodeTransform ReadFbxNodeTransform(const FbxScene& scene, const FbxObject& model) {
        FbxNodeTransform transform;
        transform.m_translation = scene.GetVector3(model, "Lcl Translation", {});
        transform.m_rotation = scene.GetVector3(model, "Lcl Rotation", {});
        transform.m_scaling = scene.GetVector3(model, "Lcl Scaling", { 1.0, 1.0, 1.0 });
        transform.m_rotationOffset = scene.GetVector3(model, "RotationOffset", {});
        transform.m_rotationPivot = scene.GetVector3(model, "RotationPivot", {});
        transform.m_scalingOffset = scene.GetVector3(model, "ScalingOffset", {});
        transform.m_scalingPivot = scene.GetVector3(model, "ScalingPivot", {});
        transform.m_inheritType = scene.GetInteger(model, "InheritType", 0);
        // RotationActive が 0 の Model は、PreRotation・PostRotation・RotationOrder を使わない（回転なしと Xyz のまま）
        if (scene.GetInteger(model, "RotationActive", 0) != 0) {
            transform.m_preRotation = scene.GetVector3(model, "PreRotation", {});
            transform.m_postRotation = scene.GetVector3(model, "PostRotation", {});
            const std::int64_t order = scene.GetInteger(model, "RotationOrder", 0);
            if (order >= 0 && order < static_cast<std::int64_t>(kRotationAxes.size())) {
                transform.m_rotationOrder = static_cast<FbxRotationOrder>(order);
            }
            else {
                transform.m_hasUnknownRotationOrder = true;
            }
        }
        return transform;
    }

    FbxMatrix ReadFbxGeometricMatrix(const FbxScene& scene, const FbxObject& model) {
        const FbxVector3 translation = scene.GetVector3(model, "GeometricTranslation", {});
        const FbxVector3 rotation = scene.GetVector3(model, "GeometricRotation", {});
        const FbxVector3 scaling = scene.GetVector3(model, "GeometricScaling", { 1.0, 1.0, 1.0 });
        return FbxMatrix::Scaling(scaling) * FbxMatrix::RotationEuler(rotation, FbxRotationOrder::Xyz) * FbxMatrix::Translation(translation);
    }

    FbxVector3 FbxAxisConversion::ConvertDirection(const FbxVector3& direction) const {
        return {
            direction.x * m_axes[0] + direction.y * m_axes[3] + direction.z * m_axes[6],
            direction.x * m_axes[1] + direction.y * m_axes[4] + direction.z * m_axes[7],
            direction.x * m_axes[2] + direction.y * m_axes[5] + direction.z * m_axes[8],
        };
    }

    FbxVector3 FbxAxisConversion::ConvertPosition(const FbxVector3& position) const {
        const FbxVector3 converted = ConvertDirection(position);
        return { converted.x * m_unitScale, converted.y * m_unitScale, converted.z * m_unitScale };
    }

    FbxMatrix FbxAxisConversion::ConvertRotation(const FbxMatrix& rotation) const {
        // ファイルの軸での回転 L（v L）は、直した軸では Aᵀ L A（v' = v A なので、v' Aᵀ L A）
        FbxMatrix result;
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                double sum = 0.0;
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t j = 0; j < 3; ++j) {
                        sum += m_axes[i * 3 + row] * rotation.Get(i, j) * m_axes[j * 3 + column];
                    }
                }
                result.Set(row, column, sum);
            }
        }
        return result;
    }

    FbxAxisConversion ReadFbxAxisConversion(const FbxScene& scene) {
        FbxAxisConversion conversion;
        const std::int64_t upAxis = scene.GetGlobalInteger("UpAxis", 1);
        const std::int64_t frontAxis = scene.GetGlobalInteger("FrontAxis", 2);
        const std::int64_t coordAxis = scene.GetGlobalInteger("CoordAxis", 0);
        const auto isAxis = [](std::int64_t axis) { return axis >= 0 && axis <= 2; };
        if (isAxis(upAxis) && isAxis(frontAxis) && isAxis(coordAxis) && upAxis != frontAxis && upAxis != coordAxis && frontAxis != coordAxis) {
            // ファイルの軸を「X が右（CoordAxis）、Y が上（UpAxis）、Z が手前（FrontAxis）」の右手系に並べ、X の符号を変える（左手系へ）
            std::array<double, 9> axes{};
            axes[static_cast<std::size_t>(coordAxis) * 3 + 0] = -GetSign(scene.GetGlobalInteger("CoordAxisSign", 1));
            axes[static_cast<std::size_t>(upAxis) * 3 + 1] = GetSign(scene.GetGlobalInteger("UpAxisSign", 1));
            axes[static_cast<std::size_t>(frontAxis) * 3 + 2] = GetSign(scene.GetGlobalInteger("FrontAxisSign", 1));
            conversion.m_axes = axes;
        }
        else {
            conversion.m_hasInvalidAxes = true;
        }
        const std::array<double, 9>& a = conversion.m_axes;
        conversion.m_isMirrored = ComputeDeterminant3(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]) < 0.0;
        // UnitScaleFactor は、長さの 1 が何 cm か（既定 1）
        const double unitScaleFactor = scene.GetGlobalNumber("UnitScaleFactor", 1.0);
        if (std::isfinite(unitScaleFactor) && unitScaleFactor > 0.0) {
            conversion.m_unitScale = unitScaleFactor * 0.01;
        }
        return conversion;
    }

    Quaternion MakeQuaternionFromFbxRotation(const FbxMatrix& matrix) {
        // 行を直交に直す（1 行目をそのまま、2 行目から 1 行目の成分を引き、3 行目は外積で作る。大きさと、鏡に写す成分は外れる）
        FbxVector3 row0 = GetRow(matrix, 0);
        FbxVector3 row1 = GetRow(matrix, 1);
        const double length0 = std::sqrt(Dot(row0, row0));
        if (!(length0 > 0.0) || !std::isfinite(length0)) {
            return Quaternion::Identity();
        }
        row0 = { row0.x / length0, row0.y / length0, row0.z / length0 };
        const double along = Dot(row1, row0);
        row1 = { row1.x - along * row0.x, row1.y - along * row0.y, row1.z - along * row0.z };
        const double length1 = std::sqrt(Dot(row1, row1));
        if (!(length1 > 0.0) || !std::isfinite(length1)) {
            return Quaternion::Identity();
        }
        row1 = { row1.x / length1, row1.y / length1, row1.z / length1 };
        const FbxVector3 row2 = Cross(row0, row1);
        // 行ベクトルの形の回転の行列（XMMatrixRotationQuaternion の並び）から Quaternion を取る（対角の和がいちばん大きい成分から求める）
        const double r00 = row0.x;
        const double r01 = row0.y;
        const double r02 = row0.z;
        const double r10 = row1.x;
        const double r11 = row1.y;
        const double r12 = row1.z;
        const double r20 = row2.x;
        const double r21 = row2.y;
        const double r22 = row2.z;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double w = 1.0;
        const double trace = r00 + r11 + r22;
        if (trace > 0.0) {
            const double s = std::sqrt(trace + 1.0) * 2.0;
            w = s * 0.25;
            x = (r12 - r21) / s;
            y = (r20 - r02) / s;
            z = (r01 - r10) / s;
        }
        else if (r00 > r11 && r00 > r22) {
            const double s = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
            x = s * 0.25;
            w = (r12 - r21) / s;
            y = (r01 + r10) / s;
            z = (r02 + r20) / s;
        }
        else if (r11 > r22) {
            const double s = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
            y = s * 0.25;
            w = (r20 - r02) / s;
            x = (r01 + r10) / s;
            z = (r12 + r21) / s;
        }
        else {
            const double s = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
            z = s * 0.25;
            w = (r01 - r10) / s;
            x = (r02 + r20) / s;
            y = (r12 + r21) / s;
        }
        const double length = std::sqrt(x * x + y * y + z * z + w * w);
        if (!(length > 0.0) || !std::isfinite(length)) {
            return Quaternion::Identity();
        }
        return Quaternion(static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length), static_cast<float>(w / length)).Normalized();
    }
} // namespace Engine
