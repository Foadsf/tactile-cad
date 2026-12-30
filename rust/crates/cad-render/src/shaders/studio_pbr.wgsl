struct CameraUniform {
    view_proj: mat4x4<f32>,
    inv_view_proj: mat4x4<f32>,
    eye_pos: vec3<f32>,
    selected_pick_id: u32,
    clip_plane: vec4<f32>, // xyz = outward normal, w = offset; disabled when length(xyz) == 0
    viewport_px: vec4<f32>, // xy = viewport px, z = edge width px, w = pad
};

@group(0) @binding(0)
var<uniform> cam: CameraUniform;

struct VsIn {
    @location(0) pos: vec3<f32>,
    @location(1) normal: vec3<f32>,
    @location(2) pick_id: u32,
};

struct VsOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) world_pos: vec3<f32>,
    @location(1) normal: vec3<f32>,
    @location(2) @interpolate(flat) pick_id: u32,
};

@vertex
fn vs_main(in: VsIn) -> VsOut {
    var out: VsOut;
    out.clip_pos = cam.view_proj * vec4<f32>(in.pos, 1.0);
    out.world_pos = in.pos;
    out.normal = normalize(in.normal);
    out.pick_id = in.pick_id;
    return out;
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    if (dot(cam.clip_plane.xyz, cam.clip_plane.xyz) > 0.001) {
        if (dot(in.world_pos, cam.clip_plane.xyz) + cam.clip_plane.w > 0.0) {
            discard;
        }
    }

    let n = normalize(in.normal);
    let v = normalize(cam.eye_pos - in.world_pos);
    let is_selected = in.pick_id == cam.selected_pick_id && in.pick_id != 0u;

    // Low-chroma bead-blasted aluminum vs precision teal selection highlight
    let albedo = select(vec3<f32>(0.78, 0.80, 0.82), vec3<f32>(0.106, 0.420, 0.388), is_selected);

    // Soft 3-point industrial studio rig
    let key_dir = normalize(vec3<f32>(0.55, -0.45, 0.72));
    let fill_dir = normalize(vec3<f32>(-0.65, 0.55, 0.35));
    let key_ndotl = max(dot(n, key_dir), 0.0);
    let fill_ndotl = max(dot(n, fill_dir), 0.0) * 0.30;

    // Microfacet-inspired specular lobe
    let h = normalize(key_dir + v);
    let ndoth = max(dot(n, h), 0.0);
    let spec = pow(ndoth, 56.0) * 0.26;

    // Screen-space GTAO / cavity crease darkening from screen-space normal & position derivatives
    let dn = length(dpdx(n)) + length(dpdy(n));
    let dp = max(length(dpdx(in.world_pos)) + length(dpdy(in.world_pos)), 0.001);
    let cavity_ao = clamp(1.0 - clamp((dn / dp) * 0.32, 0.0, 0.28), 0.72, 1.0);
    let ground_ao = mix(0.82, 1.0, clamp(in.world_pos.z / 8.0, 0.0, 1.0));
    let ssao = cavity_ao * ground_ao;

    let hemi = mix(vec3<f32>(0.26, 0.27, 0.29), vec3<f32>(0.42, 0.43, 0.45), n.z * 0.5 + 0.5);
    let rim = pow(1.0 - max(dot(n, v), 0.0), 3.0) * 0.14;

    let color = albedo * (hemi + key_ndotl * 0.68 + fill_ndotl) * ssao + vec3<f32>(spec + rim);
    return vec4<f32>(color, 1.0);
}
