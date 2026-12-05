#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 extentUv;
} ubuf;
layout(binding = 1) uniform sampler2D source;

// Nine normalized Gaussian taps (sigma = radius / 3). The outermost
// taps reach exactly the requested radius, independent of display scale.
vec4 gaussianBlur(vec2 uv, vec2 stepUv) {
    vec4 sum = texture(source, uv);
    sum += (texture(source, uv + stepUv) + texture(source, uv - stepUv)) * 0.75483960;
    sum += (texture(source, uv + 2.0 * stepUv) + texture(source, uv - 2.0 * stepUv)) * 0.32465247;
    sum += (texture(source, uv + 3.0 * stepUv) + texture(source, uv - 3.0 * stepUv)) * 0.07955951;
    sum += (texture(source, uv + 4.0 * stepUv) + texture(source, uv - 4.0 * stepUv)) * 0.01110900;
    return sum / 3.34032116;
}

void main() {
    fragColor = gaussianBlur(qt_TexCoord0, ubuf.extentUv / 4.0) * ubuf.qt_Opacity;
}
