// 本体の画像の不透明度だけを取り出す (docs/s5-sources.md)。CPU で輪郭を探すので、読み戻す量を 1/8 にする
Texture2D<float4> image : register(t0);

float4 vsmain(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0); }

float psmain(float4 position : SV_Position) : SV_Target { return image.Load(int3(position.xy, 0)).a; }
