Texture2D<float4> a : register(t0);
Texture2D<float4> b : register(t1);
RWByteAddressBuffer result : register(u0);
cbuffer Pointer : register(b0) { uint x; uint y; };

uint2 Coverage(Texture2D<float4> image) {
    uint width, height;
    image.GetDimensions(width, height);
    uint2 covered = 0;
    if (x >= width || y >= height) return covered;

    covered.x = image.Load(int3(x, y, 0)).a > 0;
    covered.y = covered.x;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int2 sample_point = int2(x, y) + int2(dx, dy);
            if (any(sample_point < 0) || sample_point.x >= int(width) || sample_point.y >= int(height))
                covered.y = 0;
            else if (image.Load(int3(sample_point, 0)).a <= 0)
                covered.y = 0;
        }
    }
    return covered;
}

[numthreads(1, 1, 1)] void main() {
    uint2 first = Coverage(a), second = Coverage(b);
    result.Store(0, (first.x > 0 ? 1 : 0) | (second.x > 0 ? 2 : 0));
    result.Store(4, (first.y > 0 ? 1 : 0) | (second.y > 0 ? 2 : 0));
}
