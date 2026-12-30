struct CameraUniform {
    view_proj: mat4x4<f32>,
    inv_view_proj: mat4x4<f32>,
    eye_pos: vec3<f32>,
    selected_pick_id: u32,
    clip_plane: vec4<f32>,
};

@group(0) @binding(0)
var<uniform> cam: CameraUniform;

struct PickIn {
    @location(0) pos: vec3<f32>,
    @location(1) pick_id: u32,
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

@fragment
fn fs_pick(in: PickOut) -> @location(0) u32 {
    return in.pick_id;
}
