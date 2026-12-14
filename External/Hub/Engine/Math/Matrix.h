#pragma once

#include <array>

#include "Hub/Engine/Math/Quaternion.h"
#include "Hub/Engine/Math/Vector3.h"
#include "Hub/Engine/Math/Vector4.h"

namespace hub {
    /// @brief 4x4 の行列。行優先で持ち、行ベクトルに右から掛ける（v * M）。
    /// @note  合成は A * B で「A の後に B」を表す（DirectXMath と同じ）。
    ///        メモリの並びは DirectXMath の XMFLOAT4X4 と同じ（行優先）。HLSL の定数バッファへ転置せずに渡すには、シェーダー側を row_major にする（DX11-HLSL-009）。
    class Matrix final {
    public:
        /// @brief 単位行列で作る。
        constexpr Matrix() noexcept
            : m_elements{ 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f } {}

        /// @brief 16 個の要素（行優先の順）から作る。
        explicit constexpr Matrix(const std::array<float, 16>& elements) noexcept : m_elements(elements) {}

        [[nodiscard]] static constexpr Matrix Identity() noexcept { return {}; }

        /// @brief 平行移動。
        [[nodiscard]] static Matrix Translation(const Vector3& translation) noexcept;

        /// @brief 拡大縮小。
        [[nodiscard]] static Matrix Scaling(const Vector3& scale) noexcept;

        /// @brief 回転。
        [[nodiscard]] static Matrix Rotation(const Quaternion& rotation) noexcept;

        /// @brief 拡大縮小 → 回転 → 平行移動をまとめた行列（Transform の行列を作るとき用）。
        [[nodiscard]] static Matrix FromTranslationRotationScale(const Vector3& translation, const Quaternion& rotation, const Vector3& scale) noexcept;

        /// @brief カメラのビュー行列（左手系）。
        [[nodiscard]] static Matrix LookAt(const Vector3& eye, const Vector3& target, const Vector3& up) noexcept;

        /// @brief カメラのビュー行列（左手系）。target の代わりに向きで指定する（位置が大きくても向きの精度が落ちない）。
        /// @param eye       カメラの位置
        /// @param direction 見る向き（正規化しなくてよい）
        /// @param up        上にしたい向き
        [[nodiscard]] static Matrix LookTo(const Vector3& eye, const Vector3& direction, const Vector3& up) noexcept;

        /// @brief 透視投影の行列（左手系。深度は 0〜1）。
        /// @param fovY   縦の画角（ラジアン）
        /// @param aspect 幅 / 高さ
        [[nodiscard]] static Matrix Perspective(float fovY, float aspect, float nearZ, float farZ) noexcept;

        /// @brief 平行投影の行列（左手系。深度は 0〜1）。
        [[nodiscard]] static Matrix Orthographic(float width, float height, float nearZ, float farZ) noexcept;

        /// @brief 「この変換の後に rhs の変換」をまとめた行列。
        [[nodiscard]] Matrix operator*(const Matrix& rhs) const noexcept;
        Matrix& operator*=(const Matrix& rhs) noexcept { return *this = *this * rhs; }
        [[nodiscard]] constexpr bool operator==(const Matrix& rhs) const noexcept = default;

        /// @brief 逆行列。逆行列がないときは単位行列を返し、outIsInvertible を false にする。
        /// @note  逆行列があるかは、行の長さの積に対する行列式の比で判定する（全体の大きさが小さいだけの行列は逆行列あり）。
        ///        アフィン変換（4 列目が 0, 0, 0, 1）では左上の 3x3 だけで判定する（平行移動の大きさに左右されない）。
        [[nodiscard]] Matrix Inverse(bool* outIsInvertible = nullptr) const noexcept;

        /// @brief 転置行列。
        [[nodiscard]] Matrix Transposed() const noexcept;

        /// @brief 点を変換する（平行移動を含む）。
        [[nodiscard]] Vector3 TransformPoint(const Vector3& point) const noexcept;

        /// @brief 方向を変換する（平行移動を含まない）。
        [[nodiscard]] Vector3 TransformDirection(const Vector3& direction) const noexcept;

        /// @brief 要素（row 行 column 列）。
        [[nodiscard]] constexpr float Get(int row, int column) const noexcept { return m_elements[static_cast<std::size_t>(row * 4 + column)]; }

        /// @brief 要素（row 行 column 列）を設定する。
        constexpr void Set(int row, int column, float value) noexcept { m_elements[static_cast<std::size_t>(row * 4 + column)] = value; }

        /// @brief 行優先で並んだ 16 個の要素（定数バッファへ写すとき用）。
        [[nodiscard]] const float* GetData() const noexcept { return m_elements.data(); }

    private:
        std::array<float, 16> m_elements;
    };
} // namespace hub
