// キューブマップの面と向きの対応（D3D の並び: +X、−X、+Y、−Y、+Z、−Z）。空から作る環境の光の作る側（EnvironmentBuild.hlsli。9e1c）と、パストレースの
// 環境の累積和（PathTraceEnvironmentTableCS と PathTraceEnvironment.hlsli。PT4）が共有する。
#ifndef ENGINE_CUBE_MAP_FACE_HLSLI
#define ENGINE_CUBE_MAP_FACE_HLSLI

// キューブマップの面（D3D の並び: +X、−X、+Y、−Y、+Z、−Z）と、面の中の位置（0〜1。左上が 0、v は下へ増える）から、ワールドの向き（長さ 1）を作る。
// D3D の面の選び方（向きの成分の絶対値が一番大きい軸で面を選び、残りの 2 成分を面の中の位置にする）の逆
float3 GetCubeMapDirection(uint face, float2 position)
{
    const float2 st = position * 2.0f - 1.0f; // −1〜1（s は右へ、t は下へ増える）
    float3 direction;
    switch (face)
    {
    case 0: direction = float3(1.0f, -st.y, -st.x); break;
    case 1: direction = float3(-1.0f, -st.y, st.x); break;
    case 2: direction = float3(st.x, 1.0f, st.y); break;
    case 3: direction = float3(st.x, -1.0f, -st.y); break;
    case 4: direction = float3(st.x, -st.y, 1.0f); break;
    default: direction = float3(-st.x, -st.y, -1.0f); break;
    }
    return normalize(direction);
}

// ワールドの向き（長さは何でもよい。0 でないこと）から、キューブマップの面（D3D の並び）と、面の中の位置（0〜1。左上が 0、v は下へ増える）を出す。
// GetCubeMapDirection の逆（D3D の面の選び方: 向きの成分の絶対値が一番大きい軸で面を選ぶ。同じ大きさなら X、Y、Z の順）
uint GetCubeMapFace(float3 direction, out float2 position)
{
    const float3 magnitude = abs(direction);
    uint face;
    float2 st;
    float major;
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
    {
        face = direction.x >= 0.0f ? 0u : 1u;
        major = magnitude.x;
        st = direction.x >= 0.0f ? float2(-direction.z, -direction.y) : float2(direction.z, -direction.y);
    }
    else if (magnitude.y >= magnitude.z)
    {
        face = direction.y >= 0.0f ? 2u : 3u;
        major = magnitude.y;
        st = direction.y >= 0.0f ? float2(direction.x, direction.z) : float2(direction.x, -direction.z);
    }
    else
    {
        face = direction.z >= 0.0f ? 4u : 5u;
        major = magnitude.z;
        st = direction.z >= 0.0f ? float2(direction.x, -direction.y) : float2(-direction.x, -direction.y);
    }
    position = saturate(st / major * 0.5f + 0.5f);
    return face;
}

#endif // ENGINE_CUBE_MAP_FACE_HLSLI
