#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Engine/Graphics/Resources/FbxScene.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    // このヘッダーには、FBX の変換の式の型（FbxRotationOrder、FbxMatrix、FbxNodeTransform、FbxAxisConversion）を一緒に置く（どれも FBX の Model の
    // 行列を求める 1 つの式の部品で、別のヘッダーに分けると include が増えるだけのため。CPP-HDR-005 の SHOULD から外れる理由。単位 ① のレビューの D14）。

    /// @brief オイラー角の回す順（FBX の RotationOrder の番号の順。名前は、先に回す軸から）。
    enum class FbxRotationOrder : std::uint8_t {
        Xyz, ///< X → Y → Z（既定。PreRotation と PostRotation は、いつもこの順）
        Xzy,
        Yzx,
        Yxz,
        Zxy,
        Zyx,
    };

    /// @brief FBX の変換の計算に使う 4×4 の行列（double。9 の段の 9m5 の ④）。
    /// @note  行優先で持ち、行ベクトルに右から掛ける（v * M）。A * B は「A の後に B」（このフレームワークの Matrix と同じ決まり）。
    ///        FBX のファイルの行列（16 個の数。平行移動が 13〜15 番目）は、この並びのまま読める。FBX の文書の式（列ベクトル）とは、掛ける順が逆になる。
    ///        どの行列もアフィン（4 列目が 0, 0, 0, 1）として扱う。
    struct FbxMatrix final {
        std::array<double, 16> m_elements{ 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0 };

        [[nodiscard]] double Get(std::size_t row, std::size_t column) const { return m_elements[row * 4 + column]; }
        void Set(std::size_t row, std::size_t column, double value) { m_elements[row * 4 + column] = value; }

        /// @brief 「この行列の後に rhs」。
        [[nodiscard]] FbxMatrix operator*(const FbxMatrix& rhs) const;

        [[nodiscard]] static FbxMatrix Translation(const FbxVector3& translation);
        [[nodiscard]] static FbxMatrix Scaling(const FbxVector3& scale);
        /// @brief オイラー角（度）の回転。order の順に、それぞれの軸の周りに回す。
        [[nodiscard]] static FbxMatrix RotationEuler(const FbxVector3& degrees, FbxRotationOrder order);
        /// @brief ファイルの 16 個の数から作る（16 個でなければ、単位行列）。
        [[nodiscard]] static FbxMatrix FromFile(std::span<const double> values);

        /// @brief アフィンの逆行列。
        /// @param outIsInvertible 逆行列があるか（左上の 3×3 の行列式が 0 か、有限でなければ false。そのときは単位行列を返す）
        [[nodiscard]] FbxMatrix Inverse(bool* outIsInvertible = nullptr) const;
        /// @brief 左上の 3×3 の行列式。
        [[nodiscard]] double GetDeterminant3() const;
        /// @brief 点を移す（平行移動も掛ける）。
        [[nodiscard]] FbxVector3 TransformPoint(const FbxVector3& point) const;
        /// @brief 向きを移す（左上の 3×3 だけを掛ける）。
        [[nodiscard]] FbxVector3 TransformDirection(const FbxVector3& direction) const;
        /// @brief 平行移動（4 行目）。
        [[nodiscard]] FbxVector3 GetTranslation() const { return { Get(3, 0), Get(3, 1), Get(3, 2) }; }
        /// @brief 左上の 3×3 の、3 つの行の長さの平均（一様な大きさなら、その倍率）。
        [[nodiscard]] double GetAverageScale() const;
        /// @brief 左上の 3×3 が、一様な大きさ × 回転か（3 つの行の長さがそろい、互いに直交して、行列式が正）。
        /// @param tolerance 長さの比と、行どうしの内積（長さで割った値）の許す幅
        [[nodiscard]] bool IsUniformScaleRotation(double tolerance) const;
        /// @brief 全部の要素が有限か。
        [[nodiscard]] bool IsFinite() const;
    };

    /// @brief Model の変換の値（Properties70 の欄。物に無ければ、Definitions の既定の値）。
    /// @note  FBX の文書の式（列ベクトル）は、ローカル = T × Roff × Rp × Rpre × R × Rpost⁻¹ × Rp⁻¹ × Soff × Sp × S × Sp⁻¹。
    ///        ComputeLocalMatrix は、これを行ベクトルの順（右から左へ読んだ順）で掛ける。
    ///        RotationActive が 0 の Model は、PreRotation・PostRotation・RotationOrder を使わない（読むときに、回転なしと Xyz にしてある）。
    struct FbxNodeTransform final {
        FbxVector3 m_translation;              ///< Lcl Translation
        FbxVector3 m_rotation;                 ///< Lcl Rotation（度）
        FbxVector3 m_scaling{ 1.0, 1.0, 1.0 }; ///< Lcl Scaling
        FbxVector3 m_preRotation;              ///< PreRotation（度。Xyz の順）
        FbxVector3 m_postRotation;             ///< PostRotation（度。Xyz の順）
        FbxVector3 m_rotationOffset;           ///< RotationOffset
        FbxVector3 m_rotationPivot;            ///< RotationPivot
        FbxVector3 m_scalingOffset;            ///< ScalingOffset
        FbxVector3 m_scalingPivot;             ///< ScalingPivot
        FbxRotationOrder m_rotationOrder = FbxRotationOrder::Xyz;
        std::int64_t m_inheritType = 0;         ///< InheritType（0: RrSs、1: RSrs、2: Rrs。大きさが 1 なら、どれも同じ結果。読むだけで、今は使わない（D20））
        bool m_hasUnknownRotationOrder = false; ///< RotationOrder が 0〜5 でなかった（Xyz として読む）

        /// @brief 既定の値（m_translation、m_rotation、m_scaling）でのローカルの行列。
        [[nodiscard]] FbxMatrix ComputeLocalMatrix() const { return ComputeLocalMatrix(m_translation, m_rotation, m_scaling); }
        /// @brief 移動・回転（度）・大きさを渡した値に替えたときのローカルの行列（アニメの曲線の値で使う）。
        [[nodiscard]] FbxMatrix ComputeLocalMatrix(const FbxVector3& translation, const FbxVector3& rotation, const FbxVector3& scaling) const;
    };

    /// @brief Model の変換の値を読む。
    [[nodiscard]] FbxNodeTransform ReadFbxNodeTransform(const FbxScene& scene, const FbxObject& model);

    /// @brief Model の、形だけに掛かる変換（GeometricTranslation・GeometricRotation・GeometricScaling。子の Model には掛からない）。
    [[nodiscard]] FbxMatrix ReadFbxGeometricMatrix(const FbxScene& scene, const FbxObject& model);

    /// @brief ファイルの軸と単位を、このフレームワークの形（左手系、Y が上、前が +Z、1 = 1 m）に直す値（GlobalSettings から作る）。
    /// @note  ファイルの軸（UpAxis・FrontAxis・CoordAxis と符号）で、右手系の「X が右、Y が上、Z が手前」の形にしてから、X の符号を変える（glTF と同じ直し方）。
    ///        m_axes は、成分が 0 か ±1 の直交行列。行列式が負（ふつうの右手系のファイル）なら、鏡に写す直しなので、三角形の順を逆にする。
    struct FbxAxisConversion final {
        std::array<double, 9> m_axes{ -1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 }; ///< 3×3（行優先。行ベクトルに右から掛ける）
        double m_unitScale = 0.01;                                                    ///< ファイルの長さの 1 が何 m か（UnitScaleFactor × 0.01）
        bool m_isMirrored = true;                                                     ///< m_axes の行列式が負か
        bool m_hasInvalidAxes = false;                                                ///< 軸の値が誤り（3 つの軸が 0・1・2 の並べ替えでない）で、既定の軸で読んだ

        /// @brief 向き（法線など）を直す。
        [[nodiscard]] FbxVector3 ConvertDirection(const FbxVector3& direction) const;
        /// @brief 位置と移動を直す（軸と単位）。
        [[nodiscard]] FbxVector3 ConvertPosition(const FbxVector3& position) const;
        /// @brief 回転（左上の 3×3 が回転の行列）を直す（平行移動は 0 にする）。
        [[nodiscard]] FbxMatrix ConvertRotation(const FbxMatrix& rotation) const;
    };

    /// @brief GlobalSettings から、軸と単位の直しを作る。
    [[nodiscard]] FbxAxisConversion ReadFbxAxisConversion(const FbxScene& scene);

    /// @brief 行列の左上の 3×3 の回転を Quaternion にする（行を直交に直してから取る。大きさは外す）。
    /// @return 長さ 1 の Quaternion（3×3 がつぶれているか、有限でなければ、回転なし）
    [[nodiscard]] Quaternion MakeQuaternionFromFbxRotation(const FbxMatrix& matrix);

    /// @brief FbxVector3 を Vector3（float）にする。
    [[nodiscard]] inline Vector3 ToVector3(const FbxVector3& value) { return { static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z) }; }
} // namespace Engine
