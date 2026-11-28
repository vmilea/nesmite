#version 450

// The light over each screen pixel, added up from the lines near it. Each line's spot is a Gaussian, so
// its light over a pixel's height comes from its integral, without sampling, and the light of a line is
// the same wherever it falls on the screen's rows.

layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 2, binding = 0) uniform sampler2D beam;
layout(set = 3, binding = 0) uniform Face
{
    vec4 to_srgb[3]; // the phosphors' colors in sRGB's primaries
    float spot_dark, spot_white; // in lines
    float pixel_lines; // a screen pixel's height
    float triads_per_pixel; // 0 without a mask
    float mask_swing; // around the mean, once a pixel's width is averaged
    float lines;
    float screen_light;
};

// the integral of a Gaussian: a close fit, cheaper than the error function
vec3 spot_integral(vec3 z)
{
    return 1.0 / (1.0 + exp(-z * (1.5957 + 0.0726 * z * z)));
}

void main()
{
    float y = v_uv.y * lines;
    float first = floor(y) - 1.0;
    vec3 light = vec3(0.0);
    for (float line = max(first, 0.0); line <= first + 2.0 && line < lines; line++) {
        vec3 strength = textureLod(beam, vec2(v_uv.x, (line + 0.5) / lines), 0.0).rgb;
        vec3 per_line = 1.0 / mix(vec3(spot_dark), vec3(spot_white), sqrt(min(strength, vec3(1.0))));
        float from_middle = y - line - 0.5;
        light += strength * (spot_integral((from_middle + 0.5 * pixel_lines) * per_line) - spot_integral((from_middle - 0.5 * pixel_lines) * per_line));
    }
    light /= pixel_lines;
    if (triads_per_pixel > 0.0) {
        float triad = 6.2831853 * triads_per_pixel * gl_FragCoord.x;
        light *= 1.0 + mask_swing * cos(triad - vec3(0.0, 2.0943951, 4.1887902));
    }
    light *= screen_light;
    vec3 color = vec3(dot(to_srgb[0].rgb, light), dot(to_srgb[1].rgb, light), dot(to_srgb[2].rgb, light));
    color = clamp(color, 0.0, 1.0);
    out_color = vec4(mix(12.92 * color, 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, color)), 1.0);
}
