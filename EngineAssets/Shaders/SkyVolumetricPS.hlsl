// 手続きの空（SkyPass）のピクセルシェーダーの、体積の雲の版（9e2w の d6）。本体は SkyPixel.hlsli で、体積の雲の行進（VolumetricClouds.hlsli）を入れる。
// 体積の雲の欄（g_skyVolumetricCloudsEnabled）が 0 でないフレームだけ、SkyPass が使う（内蔵の GPU では欄が 0 のままなので、この版の PSO を作らない）。
#define ENGINE_VOLUMETRIC_CLOUDS 1
#include "SkyPixel.hlsli"
