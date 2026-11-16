#ifdef EMPTY_VERTEX
float4 main(uint id : SV_VertexID) : SV_Position {
    return float4(id & 1, (id >> 1) & 1, 0, 1);
}
#else
cbuffer Params : register(b2, space7) { uint slice; };
Texture2D<float4> input[3] : register(t5, space2);
RWTexture2D<float4> output : register(u3, space1);
[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    output[id.xy] = input[slice % 3].Load(int3(id.xy, 0));
}
#endif
