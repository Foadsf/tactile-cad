// Analytic Screen-Space Anti-Aliased Vector B-Rep Edge Ribbons (wgpu WGSL)
// Replaces jagged 1px LineList with sub-pixel smoothstep SDF coverage quads.
// SPDX-License-Identifier: MIT OR Apache-2.0

struct CameraUniform {
    view_proj: mat4x4<f32>,
    inv_view_proj: mat4x4<f32>,
    eye_pos: vec3<f32>,
    selected_pick_id: u32,
    clip_plane: vec4<f32>,
    viewport_px: vec4<f32>,
};

@group(0) @binding(0)
var<uniform> cam: CameraUniform;

struct EdgeRibbonIn {
    @location(0) pos_a: vec3<f32>,
    @location(1) pos_b: vec3<f32>,
    @location(2) corner: vec2<f32>,
    @location(3) pick_id: u32,
};

struct EdgeRibbonOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) @interpolate(flat) pick_id: u32,
    @location(1) world_pos: vec3<f32>,
    @location(2) dist_px: f32,
    @location(3) @interpolate(flat) half_w: f32,
};

@vertex
fn vs_edge(in: EdgeRibbonIn) -> EdgeRibbonOut {
    var out: EdgeRibbonOut;
    out.pick_id = in.pick_id;
    out.world_pos = in.pos_a;
    out.dist_px = 0.0;
    let base_w = max(cam.viewport_px.z, 1.35);
    let is_sel = (in.pick_id == cam.selected_pick_id) && (in.pick_id != 0u);
    let half_w = 0.5 * select(base_w, base_w * 1.75, is_sel);
    out.half_w = half_w;

    let to_eye_a = cam.eye_pos - in.pos_a;
    let to_eye_b = cam.eye_pos - in.pos_b;
    let da = max(length(to_eye_a), 1e-3);
    let db = max(length(to_eye_b), 1e-3);
    let pa = in.pos_a + (to_eye_a / da) * min(0.16, 0.0012 * da);
    let pb = in.pos_b + (to_eye_b / db) * min(0.16, 0.0012 * db);

    var clip_a = cam.view_proj * vec4<f32>(pa, 1.0);
    var clip_b = cam.view_proj * vec4<f32>(pb, 1.0);
    let min_w = 0.05;
    if (clip_a.w < min_w && clip_b.w < min_w) {
        out.clip_pos = vec4<f32>(2.0, 2.0, 2.0, 1.0);
        return out;
    }
    var wa = in.pos_a;
    var wb = in.pos_b;
    if (clip_a.w < min_w) {
        let t = (min_w - clip_a.w) / (clip_b.w - clip_a.w);
        clip_a = mix(clip_a, clip_b, t);
        wa = mix(in.pos_a, in.pos_b, t);
    } else if (clip_b.w < min_w) {
        let t = (min_w - clip_b.w) / (clip_a.w - clip_b.w);
        clip_b = mix(clip_b, clip_a, t);
        wb = mix(in.pos_b, in.pos_a, t);
    }

    let vp = max(cam.viewport_px.xy, vec2<f32>(1.0, 1.0));
    let px_a = (clip_a.xy / clip_a.w) * 0.5 * vp;
    let px_b = (clip_b.xy / clip_b.w) * 0.5 * vp;
    let seg = px_b - px_a;
    let seg_len = length(seg);
    let dir = select(vec2<f32>(1.0, 0.0), seg / seg_len, seg_len > 1e-3);
    let perp = vec2<f32>(-dir.y, dir.x);

    let ext = half_w + 1.15;
    var base_clip = mix(clip_a, clip_b, in.corner.x);
    out.world_pos = mix(wa, wb, in.corner.x);
    let end_sign = select(1.0, -1.0, in.corner.x < 0.5);
    let offset_px = perp * (in.corner.y * ext) + dir * (end_sign * min(half_w * 0.65, 0.85));
    let offset_ndc = offset_px / (0.5 * vp);
    base_clip.x += offset_ndc.x * base_clip.w;
    base_clip.y += offset_ndc.y * base_clip.w;

    out.clip_pos = base_clip;
    out.dist_px = in.corner.y * ext;
    return out;
}

@fragment
fn fs_edge(in: EdgeRibbonOut) -> @location(0) vec4<f32> {
    if (dot(cam.clip_plane.xyz, cam.clip_plane.xyz) > 0.001) {
        if (dot(in.world_pos, cam.clip_plane.xyz) + cam.clip_plane.w > 0.0) {
            discard;
        }
    }
    let cov = 1.0 - smoothstep(max(0.0, in.half_w - 0.55), in.half_w + 0.85, abs(in.dist_px));
    if (cov < 0.015) {
        discard;
    }
    let is_selected = in.pick_id == cam.selected_pick_id && in.pick_id != 0u;
    let col = select(vec3<f32>(0.09, 0.14, 0.22), vec3<f32>(0.85, 0.48, 0.10), is_selected);
    let alpha = select(0.90, 1.0, is_selected);
    return vec4<f32>(col, alpha * cov);
}
