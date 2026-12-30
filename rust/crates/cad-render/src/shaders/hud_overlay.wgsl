// Native GPU SDF Rounded-Rect Floating HUD Capsule Overlay (wgpu)
// SPDX-License-Identifier: MIT OR Apache-2.0

struct HudUniform {
    viewport : vec2<f32>,
    _pad     : vec2<f32>,
};

@group(0) @binding(0) var<uniform> hud : HudUniform;

struct VsIn {
    @location(0) corner   : vec2<f32>, // [0..1, 0..1]
    @location(1) rect_px  : vec4<f32>, // x, y, w, h in px
    @location(2) fill_col : vec4<f32>,
    @location(3) bdr_col  : vec4<f32>,
    @location(4) radius   : f32,
};

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) local_px : vec2<f32>,
    @location(1) size_px  : vec2<f32>,
    @location(2) fill_col : vec4<f32>,
    @location(3) bdr_col  : vec4<f32>,
    @location(4) radius   : f32,
};

@vertex
fn vs_main(in : VsIn) -> VsOut {
    let p_px = in.rect_px.xy + in.corner * in.rect_px.zw;
    let ndc = vec2<f32>(
        (p_px.x / max(hud.viewport.x, 1.0)) * 2.0 - 1.0,
        1.0 - (p_px.y / max(hud.viewport.y, 1.0)) * 2.0,
    );
    var o : VsOut;
    o.pos = vec4<f32>(ndc, 0.0, 1.0);
    o.local_px = in.corner * in.rect_px.zw;
    o.size_px = in.rect_px.zw;
    o.fill_col = in.fill_col;
    o.bdr_col = in.bdr_col;
    o.radius = in.radius;
    return o;
}

@fragment
fn fs_main(in : VsOut) -> @location(0) vec4<f32> {
    let half_sz = in.size_px * 0.5;
    let p = abs(in.local_px - half_sz) - (half_sz - vec2<f32>(in.radius));
    let dist = length(max(p, vec2<f32>(0.0))) + min(max(p.x, p.y), 0.0) - in.radius;
    let aa = 1.0 - smoothstep(-0.75, 0.75, dist);
    if (aa <= 0.001) { discard; }
    let border_t = smoothstep(-1.75, -0.5, dist);
    let col = mix(in.fill_col, in.bdr_col, border_t * in.bdr_col.a);
    return vec4<f32>(col.rgb, col.a * aa);
}
