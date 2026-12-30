// Hierarchical R32Uint GPU Pick-ID Shader: Faces (4), Edges (2), and Screen-Space Vertex/Midpoint Quads (1)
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

struct PickIn {
    @location(0) pos: vec3<f32>,
    @location(1) pick_id: u32,
};

struct PickVertIn {
    @location(0) pos: vec3<f32>,
    @location(1) corner: vec2<f32>,
    @location(2) pick_id: u32,
};

struct PickOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) @interpolate(flat) pick_id: u32,
};

@vertex
fn vs_pick(in: PickIn) -> PickOut {
    var out: PickOut;
    out.clip_pos = cam.view_proj * vec4<f32>(in.pos, 1.0);
    out.pick_id = in.pick_id;
    return out;
}

@vertex
fn vs_pick_vertex(in: PickVertIn) -> PickOut {
    var out: PickOut;
    let to_eye = cam.eye_pos - in.pos;
    let d = max(length(to_eye), 1e-3);
    let nudged = in.pos + (to_eye / d) * min(0.28, 0.0022 * d);
    var clip = cam.view_proj * vec4<f32>(nudged, 1.0);
    let vp = max(cam.viewport_px.xy, vec2<f32>(1.0, 1.0));
    let half_px = 3.5;
    let ndc_off = (in.corner * half_px) / (0.5 * vp);
    clip.x += ndc_off.x * clip.w;
    clip.y += ndc_off.y * clip.w;
    out.clip_pos = clip;
    out.pick_id = in.pick_id;
    return out;
}

@fragment
fn fs_pick(in: PickOut) -> @location(0) u32 {
    return in.pick_id;
}
