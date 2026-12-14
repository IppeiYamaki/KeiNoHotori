// 標準の Sprite と SpriteText のシェーダーの頂点シェーダー。四角ごとの頂点（4 つの角のクリップ空間の xy、UV の四角、色、縁取りの色と字の値）と SV_VertexID（0〜3）から、
// 画面の 2D の四角の角を作る（SpritePass が三角形の帯で 4 頂点 × 四角の数を描く）。角は SpritePass が画面の画素からクリップ空間にして写すので、
// cbuffer は使わない。

struct VS_IN
{
    float2 Corner0 : CORNER0;    // 絵の左上の角（クリップ空間の xy。C++ の SpriteInstance::m_corners[0]）
    float2 Corner1 : CORNER1;    // 絵の右上の角
    float2 Corner2 : CORNER2;    // 絵の左下の角
    float2 Corner3 : CORNER3;    // 絵の右下の角
    float4 UvRect : UVRECT0;     // 絵の左上の角の UV（xy）と右下の角の UV（zw）
    float4 Color : COLOR0;       // テクスチャに掛ける色（乗算済みでないアルファ。字では字の色）
    float4 OutlineColor : OUTLINECOLOR0; // 縁取りの色（SpriteText だけが使う）
    float4 TextParams : TEXTPARAMS0;     // x が縁取りの外の縁の SDF の値、y が上に重ねる字の色の A（SpriteText だけが使う）
    uint VertexId : SV_VertexID; // 角の番号（0 左上、1 右上、2 左下、3 右下。三角形の帯の順）
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;
    float4 OutlineColor : COLOR1;
    float4 TextParams : TEXCOORD1;
};

VS_OUT main(VS_IN In)
{
    // 角の番号の 1 のビットが右、2 のビットが下
    const bool isRight = (In.VertexId & 1) != 0;
    const bool isBottom = (In.VertexId & 2) != 0;
    const float2 topCorner = isRight ? In.Corner1 : In.Corner0;
    const float2 bottomCorner = isRight ? In.Corner3 : In.Corner2;

    VS_OUT Out;
    // 画面に重ねるので、深度は手前の面（z = 0）にする（SpritePass は深度を LESS_EQUAL で比べ、書かない）
    Out.Position = float4(isBottom ? bottomCorner : topCorner, 0.0f, 1.0f);
    Out.TexCoord = float2(isRight ? In.UvRect.z : In.UvRect.x, isBottom ? In.UvRect.w : In.UvRect.y);
    Out.Color = In.Color;
    Out.OutlineColor = In.OutlineColor;
    Out.TextParams = In.TextParams;
    return Out;
}
