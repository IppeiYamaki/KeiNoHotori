#pragma once

#include <filesystem>

#include "Engine/Graphics/StandardVertexLayout.h"

namespace Engine {
    /// @brief Game のシェーダーの読み方（AssetManager::LoadShader に渡す。8h）。
    /// @note  パスは Assets/Shaders からの相対パスで、元の .hlsl の名前を書く（区切りは / か \。英字の大文字小文字は区別しない。ルートの付いた物と .. は読まない。
    ///        AssetManager は、ビルドが実行ファイルの隣の Assets/Shaders/ の下（.hlsl と同じフォルダの形）に出した <名前>.cso を読む。テクスチャのように Assets からの
    ///        "Shaders/..." や、"Assets/Shaders/..." とは書かない）。名前の終わりで種類を確かめる（頂点シェーダーの欄は VS.hlsl、
    ///        ピクセルシェーダーの欄は PS.hlsl で終わること。Directory.Build.targets の規則と同じ決まり）。
    ///        Engine の標準の .hlsl（LitVS.hlsl など）を使うときは、頭に EngineAssets/Shaders/ を付けて指す（例: "EngineAssets/Shaders/LitVS.hlsl"。AssetManager が
    ///        Engine のシェーダーのフォルダに読み替える。Game の Assets/Shaders/EngineAssets/ というフォルダは作れない）。
    ///        Game のシェーダーは、Engine の 1 本のルートシグネチャの表（Common.hlsli の cbuffer、Get*Texture()、static sampler）に従い、register と cbuffer を
    ///        書き足さない（FW12-GPU-001。表に無い番号（t、u、b11 以上、s3 以上など）を使うと、その PSO はルートシグネチャと合わずに作れない。表にある番号
    ///        （b0〜b10、s0〜s2）に自分の cbuffer やサンプラーを重ねると、PSO は作られ、Engine の値を文も無く読む）。Game の値は MaterialCB の g_custom
    ///        （Material::SetCustomParameter）で渡す。同じ desc（4 つのパスと頂点の形）で読むと、いつも同じ Shader が返る（AssetManager が Finalize まで持つ）。
    struct ShaderDesc {
        std::filesystem::path m_vertexShader;                                              ///< 頂点シェーダーの .hlsl（必須）
        std::filesystem::path m_pixelShader;                                               ///< ピクセルシェーダーの .hlsl（必須）
        std::filesystem::path m_skinnedVertexShader;                                       ///< スキンの版の頂点シェーダーの .hlsl（空なら版を持たない。m_vertexLayout にスキンの版の並びがある形だけ）
        std::filesystem::path m_rayTracedShadowPixelShader;                                ///< レイの影の版のピクセルシェーダーの .hlsl（空なら版を持たない。7c。RayQuery を使えない GPU でも読める）
        StandardVertexLayout m_vertexLayout = StandardVertexLayout::PositionNormalTexture; ///< 頂点の形（m_vertexShader の VS_IN と対応する並び）
        bool m_isDisplayColorShading = false;                                              ///< 見た目の色で計算するシェーダーか（Toon の形。Shader::SetDisplayColorShading。既定の false は、線形の色で計算するシェーダー（Lit の形）。
                                                                                           ///< 同じパスの desc は同じ Shader を返すので、最初に読んだときの値になる。9e1）
        bool m_isPbrShading = false;                                                       ///< Material の PBR の欄（金属、粗さ、法線マップ、遮蔽、発光の色）を読むシェーダーか（Shader::SetPbrShading。ShadePbrPixelPS を呼ぶ Game のシェーダー。glTF の PBR のテクスチャを読むかも、これで決まる。
                                                                                           ///< 同じパスの desc は同じ Shader を返すので、最初に読んだときの値になる。9e1）
    };
} // namespace Engine
