#pragma once

#include <chrono>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Scene/Component.h"

/// @brief フレームの時間を CSV に書く確かめの道具（描画のかくかくの調べ。2026-11-28。環境変数 G01_FRAME_LOG に書く先のパスを渡した時だけ、RiverScene が置く）。
/// @note  毎フレーム、Update に渡る deltaTime と、前の Update からの実の時間（steady_clock）を覚え、kSeconds 秒たったら（または消える時に）1 回だけ書く。
///        列: 何フレーム目、始めからの秒、deltaTime（ミリ秒）、実の間（ミリ秒）。
class FrameTimeLog final : public Engine::Component {
public:
    /// @brief 覚える長さ（秒）。
    static constexpr float kSeconds = 20.0f;

    /// @brief 書く先を決める（AddComponent の直後に呼ぶ）。
    void Setup(std::string path) { m_path = std::move(path); }

private:
    struct Row final {
        float m_time = 0.0f;
        float m_deltaMs = 0.0f;
        float m_wallMs = 0.0f;
    };

    void Update(float deltaTime) override {
        const auto now = std::chrono::steady_clock::now();
        const float wallMs = m_hasLast ? std::chrono::duration<float, std::milli>(now - m_last).count() : 0.0f;
        m_last = now;
        m_hasLast = true;
        if (m_isWritten) {
            return;
        }
        m_time += deltaTime;
        m_rows.push_back({ m_time, deltaTime * 1000.0f, wallMs });
        if (m_time >= kSeconds) {
            Write();
        }
    }

    void OnDestroy() override { Write(); }

    void Write() {
        if (m_isWritten || m_path.empty()) {
            return;
        }
        m_isWritten = true;
        std::FILE* file = nullptr;
        if (fopen_s(&file, m_path.c_str(), "w") != 0 || file == nullptr) {
            return;
        }
        std::fputs("frame,time_s,delta_ms,wall_ms\n", file);
        for (std::size_t i = 0; i < m_rows.size(); ++i) {
            std::fprintf(file, "%zu,%.4f,%.3f,%.3f\n", i, m_rows[i].m_time, m_rows[i].m_deltaMs, m_rows[i].m_wallMs);
        }
        std::fclose(file);
    }

    std::string m_path;
    std::vector<Row> m_rows;
    std::chrono::steady_clock::time_point m_last;
    bool m_hasLast = false;
    bool m_isWritten = false;
    float m_time = 0.0f;
};
