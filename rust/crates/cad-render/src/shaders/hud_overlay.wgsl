// Native GPU SDF Rounded-Rect Floating HUD Capsule Overlay + Procedural CAD Vector Icons (wgpu)
// icon_id: 0=none, 1=Push+, 2=Push-, 3=Fillet/Chamfer, 4=Undo, 5=Redo, 6=Export STEP, 7=ISO Cube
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
    @location(5) icon_id  : u32,
};

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) local_px : vec2<f32>,
    @location(1) size_px  : vec2<f32>,
    @location(2) fill_col : vec4<f32>,
    @location(3) bdr_col  : vec4<f32>,
    @location(4) radius   : f32,
    @location(5) @interpolate(flat) icon_id : u32,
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
    o.icon_id = in.icon_id;
    return o;
}

fn sd_segment(p : vec2<f32>, a : vec2<f32>, b : vec2<f32>) -> f32 {
    let pa = p - a;
    let ba = b - a;
    let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

fn eval_icon_sdf(q : vec2<f32>, icon_id : u32) -> f32 {
    if (icon_id == 1u) {
        // Push '+'
        let hbar = sd_segment(q, vec2<f32>(-6.0, 0.0), vec2<f32>(6.0, 0.0));
        let vbar = sd_segment(q, vec2<f32>(0.0, -6.0), vec2<f32>(0.0, 6.0));
        return min(hbar, vbar) - 1.25;
    }
    if (icon_id == 2u) {
        // Push '-'
        return sd_segment(q, vec2<f32>(-6.0, 0.0), vec2<f32>(6.0, 0.0)) - 1.25;
    }
    if (icon_id == 3u) {
        // Fillet / Chamfer corner arc + two tangent edges
        let v_leg = sd_segment(q, vec2<f32>(-5.5, 5.5), vec2<f32>(-5.5, -0.5));
        let h_leg = sd_segment(q, vec2<f32>(0.5, -5.5), vec2<f32>(5.5, -5.5));
        let arc_c = q - vec2<f32>(0.5, -0.5);
        var arc_d = 100.0;
        if (arc_c.x <= 0.5 && arc_c.y <= 0.5) {
            arc_d = abs(length(arc_c) - 6.0);
        }
        return min(min(v_leg, h_leg), arc_d) - 1.15;
    }
    if (icon_id == 4u) {
        // Undo curved arrow left
        let stem = sd_segment(q, vec2<f32>(-5.0, -1.5), vec2<f32>(4.5, -1.5));
        let drop = sd_segment(q, vec2<f32>(4.5, -1.5), vec2<f32>(4.5, 4.0));
        let head1 = sd_segment(q, vec2<f32>(-5.0, -1.5), vec2<f32>(-1.5, -5.0));
        let head2 = sd_segment(q, vec2<f32>(-5.0, -1.5), vec2<f32>(-1.5, 2.0));
        return min(min(stem, drop), min(head1, head2)) - 1.1;
    }
    if (icon_id == 5u) {
        // Redo curved arrow right
        let stem = sd_segment(q, vec2<f32>(5.0, -1.5), vec2<f32>(-4.5, -1.5));
        let drop = sd_segment(q, vec2<f32>(-4.5, -1.5), vec2<f32>(-4.5, 4.0));
        let head1 = sd_segment(q, vec2<f32>(5.0, -1.5), vec2<f32>(1.5, -5.0));
        let head2 = sd_segment(q, vec2<f32>(5.0, -1.5), vec2<f32>(1.5, 2.0));
        return min(min(stem, drop), min(head1, head2)) - 1.1;
    }
    if (icon_id == 6u) {
        // Export STEP tray + down arrow
        let shaft = sd_segment(q, vec2<f32>(0.0, -6.0), vec2<f32>(0.0, 2.0));
        let a1 = sd_segment(q, vec2<f32>(0.0, 2.0), vec2<f32>(-3.2, -1.2));
        let a2 = sd_segment(q, vec2<f32>(0.0, 2.0), vec2<f32>(3.2, -1.2));
        let tray = sd_segment(q, vec2<f32>(-5.5, 5.2), vec2<f32>(5.5, 5.2));
        return min(min(shaft, tray), min(a1, a2)) - 1.1;
    }
    if (icon_id == 7u) {
        // Isometric Cube wireframe (Reset View)
        let top = vec2<f32>(0.0, -5.5);
        let mid = vec2<f32>(0.0, 0.0);
        let bot = vec2<f32>(0.0, 5.5);
        let ul = vec2<f32>(-4.8, -2.7);
        let ur = vec2<f32>(4.8, -2.7);
        let ll = vec2<f32>(-4.8, 2.7);
        let lr = vec2<f32>(4.8, 2.7);
        var d = min(sd_segment(q, top, ul), sd_segment(q, top, ur));
        d = min(d, min(sd_segment(q, ul, ll), sd_segment(q, ur, lr)));
        d = min(d, min(sd_segment(q, ll, bot), sd_segment(q, lr, bot)));
        d = min(d, min(sd_segment(q, mid, bot), min(sd_segment(q, mid, ul), sd_segment(q, mid, ur))));
        return d - 0.85;
    }
    return 100.0;
}

@fragment
fn fs_main(in : VsOut) -> @location(0) vec4<f32> {
    let half_sz = in.size_px * 0.5;
    let p = abs(in.local_px - half_sz) - (half_sz - vec2<f32>(in.radius));
    let dist = length(max(p, vec2<f32>(0.0))) + min(max(p.x, p.y), 0.0) - in.radius;
    let aa = 1.0 - smoothstep(-0.75, 0.75, dist);
    if (aa <= 0.001) { discard; }
    let border_t = smoothstep(-1.75, -0.5, dist);
    var col = mix(in.fill_col, in.bdr_col, border_t * in.bdr_col.a);

    if (in.icon_id > 0u) {
        let q = in.local_px - half_sz;
        let idist = eval_icon_sdf(q, in.icon_id);
        let iaa = 1.0 - smoothstep(-0.6, 0.6, idist);
        let luma = dot(in.fill_col.rgb, vec3<f32>(0.299, 0.587, 0.114));
        let ink = select(vec3<f32>(0.99, 0.99, 1.0), vec3<f32>(0.071, 0.227, 0.388), luma > 0.65);
        col = vec4<f32>(mix(col.rgb, ink, iaa), col.a);
    }

    return vec4<f32>(col.rgb, col.a * aa);
}
