#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 tint; // Qt supplies premultiplied RGBA.
    float saturationLift;
    float brightnessLift;
    float hasScenery;
    vec2 edgeStep;
    vec4 edgeTint;
    vec4 adaptiveWeights; // edge, shadow, vibrancy, legacy pigment shade
    float adaptivePivot;
    float glassEnabled;
    float dropShadowEnabled;
    float dropShadowOpacity;
    float dropShadowAdaptive;
    vec2 shadowOffset;
} ubuf;
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D backdrop;
layout(binding = 3) uniform sampler2D shadowMask;

float displayLuma(vec3 rgb) {
    return dot(rgb, vec3(0.2126, 0.7152, 0.0722));
}

vec4 gradeBackdrop(vec4 sampleColor, float luma) {
    vec3 rgb = mix(vec3(luma), sampleColor.rgb, 1.0 + ubuf.saturationLift);
    rgb = clamp(rgb + ubuf.brightnessLift * sampleColor.a, vec3(0.0), vec3(sampleColor.a));
    return vec4(rgb, sampleColor.a);
}

float adaptation(float luma) {
    // Center a smooth transition on the pivot in the sampled color space.
    float relativeLuma = luma - clamp(ubuf.adaptivePivot, 0.0, 1.0);
    return smoothstep(-0.18, 0.18, relativeLuma);
}

vec4 vibrantFill(vec4 sampleColor) {
    // Scale chroma around the HSL midpoint instead of mixing in grey or
    // clipping RGB channels independently. Keep the hue of the blurred scene.
    vec3 rgb = sampleColor.rgb / max(sampleColor.a, 0.0001);
    float high = max(max(rgb.r, rgb.g), rgb.b);
    float low = min(min(rgb.r, rgb.g), rgb.b);
    float lightness = 0.5 * (high + low);
    float chroma = high - low;
    float availableChroma = 1.0 - abs(2.0 * lightness - 1.0);
    float saturation = chroma / max(availableChroma, 0.0001);
    float targetLightness = max(0.52, lightness * 0.70);
    float targetChroma = min(1.0, saturation * 1.45) * (1.0 - abs(2.0 * targetLightness - 1.0));
    vec3 hue = (rgb - vec3(lightness)) / max(chroma, 0.0001);
    return vec4((vec3(targetLightness) + hue * targetChroma) * sampleColor.a, sampleColor.a);
}

float innerEdgeCoverage(vec2 uv, vec2 stepUv, float glyphCoverage) {
    // Erode the mask by sampling a thin ring, including diagonals.
    // The difference is confined to the original silhouette and its counters.
    vec2 dx = vec2(stepUv.x, 0.0);
    vec2 dy = vec2(0.0, stepUv.y);
    vec2 dp = (dx + dy) * 0.70710678;
    vec2 dm = (dx - dy) * 0.70710678;
    float core = min(texture(source, uv + dx).a, texture(source, uv - dx).a);
    core = min(core, min(texture(source, uv + dy).a, texture(source, uv - dy).a));
    core = min(core, min(texture(source, uv + dp).a, texture(source, uv - dp).a));
    core = min(core, min(texture(source, uv + dm).a, texture(source, uv - dm).a));
    return max(0.0, glyphCoverage - core);
}

void main() {
    vec2 uv = qt_TexCoord0;
    float glyphCoverage = texture(source, uv).a;
    vec4 material = ubuf.tint;
    vec4 edge = ubuf.glassEnabled > 0.0 ? ubuf.edgeTint : vec4(0.0);
    vec2 edgeStep = ubuf.edgeStep;
    vec4 vibration = vec4(0.0);
    float shadowAlpha = 0.0;
    vec4 weights = vec4(0.0);
    if (ubuf.hasScenery > 0.0) {
        vec4 sampleColor = texture(backdrop, uv);
        float luma = displayLuma(sampleColor.rgb);
        weights = adaptation(luma) * clamp(ubuf.adaptiveWeights, 0.0, 1.0);
        if (ubuf.glassEnabled > 0.0) {
            // Legacy mode shades the two pigments, not the sampled backdrop.
            material.rgb *= 1.0 - weights.w;
            edge.rgb *= 1.0 - weights.w;
            material += gradeBackdrop(sampleColor, luma) * (1.0 - material.a);

            // A crisp inward rim. Extra width comes from the mask, not from blur.
            const vec4 darkRim = vec4(vec3(0.08) * 0.78, 0.78);
            edge = mix(edge, darkRim, weights.x);
            edgeStep *= 1.0 + 0.85 * weights.x;

            if (ubuf.dropShadowEnabled == 0.0 && weights.y > 0.0 && glyphCoverage < 1.0) {
                // Coverage in the glyph's antialiased footprint is reserved for
                // glass. A Gaussian of the mask supplies only the exterior halo.
                shadowAlpha = texture(shadowMask, uv).a * (1.0 - glyphCoverage) * weights.y * 0.52;
            }
            if (weights.z > 0.0 && glyphCoverage > 0.0)
                vibration = vec4((vibrantFill(sampleColor).rgb - material.rgb) * weights.z, 0.0);
        }
    }
    float edgeCoverage = glyphCoverage > 0.0 && edge.a > 0.0
        ? innerEdgeCoverage(uv, edgeStep, glyphCoverage) : 0.0;
    // Over only the edge coverage; apply the glyph antialiasing just once.
    vec4 highlight = edge - material * edge.a;
    vec4 glass = material * glyphCoverage + highlight * edgeCoverage;
    glass += vibration * (glyphCoverage - edgeCoverage);
    if (ubuf.dropShadowOpacity > 0.0) {
        // Positive offsets move the silhouette down. The glyph occludes its
        // shadow before fill opacity is applied, so white stays white.
        float strength = ubuf.dropShadowAdaptive > 0.0 ? weights.y : 1.0;
        shadowAlpha = texture(shadowMask, uv - ubuf.shadowOffset).a
            * ubuf.dropShadowOpacity * strength * (1.0 - glyphCoverage);
    }
    fragColor = (glass + vec4(0.0, 0.0, 0.0, shadowAlpha)) * ubuf.qt_Opacity;
}
