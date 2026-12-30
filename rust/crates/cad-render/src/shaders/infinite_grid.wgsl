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

struct GridOut {
    @builtin(position) clip_pos: vec4<f32>,
    @location(0) near_pt: vec3<f32>,
    @location(1) far_pt: vec3<f32>,
};

fn unproject(ndc: vec3<f32>) -> vec3<f32> {
    let p = cam.inv_view_proj * vec4<f32>(ndc, 1.0);
    return p.xyz / p.w;
}

@vertex
fn vs_grid(@builtin(vertex_index) vi: u32) -> GridOut {
    var pts = array<vec2<f32>, 6>(
        vec2<f32>(-1.0, -1.0), vec2<f32>( 1.0, -1.0), vec2<f32>( 1.0,  1.0),
        vec2<f32>(-1.0, -1.0), vec2<f32>( 1.0,  1.0), vec2<f32>(-1.0,  1.0),
    );
    let xy = pts[vi];
    var out: GridOut;
    out.clip_pos = vec4<f32>(xy, 0.0, 1.0);
    out.near_pt = unproject(vec3<f32>(xy, 0.0));
    out.far_pt = unproject(vec3<f32>(xy, 1.0));
    return out;
}

fn grid_line(coord: vec2<f32>, scale: f32) -> f32 {
    let p = coord / scale;
    let deriv = fwidth(p);
    let g = abs(fract(p - 0.5) - 0.5) / max(deriv, vec2<f32>(1e-5));
    let line = min(g.x, g.y);
    return 1.0 - clamp(line, 0.0, 1.0);
}

struct FragOut {
    @location(0) color: vec4<f32>,
    @builtin(frag_depth) depth: f32,
};

@fragment
fn fs_grid(in: GridOut) -> FragOut {
    let denom = in.far_pt.z - in.near_pt.z;
    if abs(denom) < 1e-6 {
        discard;
    }
    let t = -in.near_pt.z / denom;
    if t <= 0.0 {
        discard;
    }
    let world = in.near_pt + t * (in.far_pt - in.near_pt);
    let clip = cam.view_proj * vec4<f32>(world, 1.0);
    let depth = clip.z / clip.w;

    let dist = length(world.xy - cam.eye_pos.xy);
    let fade = 1.0 - smoothstep(120.0, 320.0, dist);
    if fade <= 0.005 {
        discard;
    }

    let minor = grid_line(world.xy, 10.0) * 0.22;
    let major = grid_line(world.xy, 50.0) * 0.45;
    let dx = abs(world.y) / max(fwidth(world.y), 1e-4);
    let dy = abs(world.x) / max(fwidth(world.x), 1e-4);
    let x_axis = 1.0 - clamp(dx, 0.0, 1.0);
    let y_axis = 1.0 - clamp(dy, 0.0, 1.0);

    var col = vec3<f32>(0.55, 0.57, 0.59);
    var alpha = max(minor, major);
    if x_axis > 0.1 {
        col = vec3<f32>(0.78, 0.26, 0.22);
        alpha = max(alpha, x_axis * 0.75);
    }
    if y_axis > 0.1 {
        col = vec3<f32>(0.16, 0.55, 0.42);
        alpha = max(alpha, y_axis * 0.75);
    }
    alpha *= fade;
    if alpha <= 0.01 {
        discard;
    }
    var out: FragOut;
    out.color = vec4<f32>(col, alpha);
    out.depth = depth;
    return out;
}
