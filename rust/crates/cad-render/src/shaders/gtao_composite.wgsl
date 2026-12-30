// 2-Pass Depth-Texture 12-Tap Horizon GTAO/SSAO Composite Shader (wgpu 4x MSAA Depth)
// SPDX-License-Identifier: MIT OR Apache-2.0

@group(0) @binding(0) var scene_tex : texture_2d<f32>;
@group(0) @binding(1) var depth_tex : texture_depth_multisampled_2d;
@group(0) @binding(2) var lin_samp  : sampler;

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) uv : vec2<f32>,
};

@vertex
fn vs_main(@builtin(vertex_index) vid : u32) -> VsOut {
    var pts = array<vec2<f32>, 3>(
        vec2<f32>(-1.0, -1.0),
        vec2<f32>( 3.0, -1.0),
        vec2<f32>(-1.0,  3.0),
    );
    let p = pts[vid];
    var o : VsOut;
    o.pos = vec4<f32>(p, 0.0, 1.0);
    o.uv = vec2<f32>(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    return o;
}

@fragment
fn fs_main(in : VsOut) -> @location(0) vec4<f32> {
    let dims = vec2<f32>(textureDimensions(scene_tex));
    let px = clamp(vec2<i32>(in.uv * dims), vec2<i32>(0), vec2<i32>(dims) - vec2<i32>(1));
    let base = textureSample(scene_tex, lin_samp, in.uv);
    let d0 = textureLoad(depth_tex, px, 0);
    if (d0 >= 0.9999) {
        return base;
    }

    // 12-tap concentric disk depth-horizon occlusion
    var dirs = array<vec2<f32>, 12>(
        vec2<f32>( 1.0,  0.0), vec2<f32>( 0.866,  0.5), vec2<f32>( 0.5,  0.866),
        vec2<f32>( 0.0,  1.0), vec2<f32>(-0.5,  0.866), vec2<f32>(-0.866,  0.5),
        vec2<f32>(-1.0,  0.0), vec2<f32>(-0.866, -0.5), vec2<f32>(-0.5, -0.866),
        vec2<f32>( 0.0, -1.0), vec2<f32>( 0.5, -0.866), vec2<f32>( 0.866, -0.5),
    );

    var occ : f32 = 0.0;
    let max_px = vec2<i32>(dims) - vec2<i32>(1);
    for (var i : i32 = 0; i < 12; i = i + 1) {
        let rad = select(6.0, 13.0, (i & 1) == 1);
        let sp = clamp(px + vec2<i32>(dirs[i] * rad), vec2<i32>(0), max_px);
        let ds = textureLoad(depth_tex, sp, 0);
        let delta = d0 - ds;
        if (delta > 0.00015 && delta < 0.014) {
            occ = occ + smoothstep(0.00015, 0.0045, delta) * (1.0 - smoothstep(0.006, 0.014, delta));
        }
    }
    let ao = clamp(1.0 - (occ / 12.0) * 0.42, 0.62, 1.0);
    return vec4<f32>(base.rgb * ao, base.a);
}
