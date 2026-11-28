#version 450

// Along each line: each point of the picture spreads its own light, by a spot as wide as it's bright.
// This is what blends a bright dither and leaves a dark one sharp.

layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 out_color;
layout(set = 2, binding = 0) uniform sampler2D drive;
layout(set = 3, binding = 0) uniform Beam
{
    float spot_dark, spot_white; // in points
    float half_gamma;
    int radius; // in points
};

void main()
{
    ivec2 here = ivec2(gl_FragCoord.xy);
    int width = textureSize(drive, 0).x;
    vec3 light = vec3(0.0);
    for (int offset = -radius; offset <= radius; offset++) {
        int x = here.x + offset;
        // the sides of the raster dim into the blanking
        if (x >= 0 && x < width) {
            vec3 root = pow(texelFetch(drive, ivec2(x, here.y), 0).rgb, vec3(half_gamma));
            vec3 per_point = 1.0 / mix(vec3(spot_dark), vec3(spot_white), root);
            light += root * root * per_point * 0.39894228 * exp(-0.5 * float(offset * offset) * per_point * per_point);
        }
    }
    out_color = vec4(light, v_color.a);
}
