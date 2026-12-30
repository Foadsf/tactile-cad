struct CameraUniform {
    view_proj: mat4x4<f32>,
    inv_view_proj: mat4x4<f32>,
    eye_pos: vec3<f32>,
    selected_pick_id: u32,
};

@group(0) @binding(0)
var<uniform> cam: CameraUniform;

struct EdgeIn {
    @location(0) pos: vec3<f32>,
    @location(1) pick_id: u32,
};

struct EdgeOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) @interpolate(flat) pick_id: u32,
};

@vertex
fn vs_edge(in: EdgeIn) -> EdgeOut {
    var out: EdgeOut;
    var clip = cam.view_proj * vec4<f32>(in.pos, 1.0);
    // Subtle depth bias prevents z-fighting against coplanar faces
    clip.z -= 0.00025 * clip.w;
    out.clip_pos = clip;
    out.pick_id = in.pick_id;
    return out;
}

@fragment
fn fs_edge(in: EdgeOut) -> @location(0) vec4<f32> {
    let is_selected = in.pick_id == cam.selected_pick_id && in.pick_id != 0u;
    let col = select(vec3<f32>(0.13, 0.15, 0.18), vec3<f32>(0.71, 0.40, 0.11), is_selected);
    return vec4<f32>(col, 1.0);
}
