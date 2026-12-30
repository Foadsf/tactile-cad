use cad_brep::{pack_pick_id, unpack_pick_id, TessellatedBody, TopoKind};
use cad_math::{Mat4, Vec3};
use wgpu::util::DeviceExt;

const MSAA_SAMPLES: u32 = 4;

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
pub struct CameraUniform {
    pub view_proj: [[f32; 4]; 4],
    pub inv_view_proj: [[f32; 4]; 4],
    pub eye_pos: [f32; 3],
    pub selected_pick_id: u32,
    pub clip_plane: [f32; 4],
    pub viewport_px: [f32; 4],
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
struct RawSolidVertex {
    position: [f32; 3],
    normal: [f32; 3],
    pick_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
struct RawEdgeVertex {
    position: [f32; 3],
    pick_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
struct RawEdgeRibbonVertex {
    pos_a: [f32; 3],
    pos_b: [f32; 3],
    corner: [f32; 2],
    pick_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
struct RawPickVertQuad {
    pos: [f32; 3],
    corner: [f32; 2],
    pick_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
struct HudUniform {
    viewport: [f32; 2],
    _pad: [f32; 2],
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HudAction {
    PushPlus,
    PushMinus,
    ToggleChamfer,
    Undo,
    Redo,
    ExportStep,
    ResetView,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
pub struct HudCapsule {
    pub rect_px: [f32; 4],
    pub fill_col: [f32; 4],
    pub bdr_col: [f32; 4],
    pub radius: f32,
    pub icon_id: u32,
}

#[derive(Debug, Clone)]
pub struct OrbitCamera {
    pub target: Vec3,
    pub yaw_rad: f64,
    pub pitch_rad: f64,
    pub distance: f64,
    pub fov_y_rad: f64,
}

impl Default for OrbitCamera {
    fn default() -> Self {
        Self {
            target: Vec3::new(25.0, 15.0, 7.5),
            yaw_rad: -0.78,
            pitch_rad: 0.58,
            distance: 95.0,
            fov_y_rad: 42.0_f64.to_radians(),
        }
    }
}

impl OrbitCamera {
    pub fn eye(&self) -> Vec3 {
        let cp = self.pitch_rad.cos();
        let offset = Vec3::new(
            self.distance * cp * self.yaw_rad.cos(),
            self.distance * cp * self.yaw_rad.sin(),
            self.distance * self.pitch_rad.sin(),
        );
        self.target + offset
    }

    pub fn orbit(&mut self, dx_px: f64, dy_px: f64) {
        self.yaw_rad -= dx_px * 0.0065;
        self.pitch_rad = (self.pitch_rad + dy_px * 0.0065).clamp(-1.48, 1.48);
    }

    pub fn zoom(&mut self, factor: f64) {
        self.distance = (self.distance * factor).clamp(15.0, 600.0);
    }

    pub fn uniform(&self, aspect: f64, selected_pick_id: u32) -> CameraUniform {
        self.uniform_with_viewport(aspect, selected_pick_id, 1280.0, 800.0, [0.0, 0.0, 0.0, 1.0])
    }

    pub fn uniform_with_viewport(
        &self,
        aspect: f64,
        selected_pick_id: u32,
        w_px: f32,
        h_px: f32,
        clip_plane: [f32; 4],
    ) -> CameraUniform {
        let eye = self.eye();
        let view = Mat4::look_at_rh(eye, self.target, Vec3::Z);
        let proj = Mat4::perspective_rh_wgpu(self.fov_y_rad, aspect.max(0.1), 0.5, 2000.0);
        let vp = proj.mul(view);
        let inv_vp = vp.invert().unwrap_or(vp);
        CameraUniform {
            view_proj: vp.0,
            inv_view_proj: inv_vp.0,
            eye_pos: eye.to_f32(),
            selected_pick_id,
            clip_plane,
            viewport_px: [w_px.max(1.0), h_px.max(1.0), 1.45, 0.0],
        }
    }
}

fn topo_priority(kind: TopoKind) -> u8 {
    match kind {
        TopoKind::Vertex => 5,
        TopoKind::Edge => 4,
        TopoKind::SketchProfile => 3,
        TopoKind::Face => 2,
        TopoKind::SolidBody => 1,
        TopoKind::None => 0,
    }
}

/// Scans an offscreen R32Uint GPU pick-buffer patch around the touch center.
/// Ranks hits strictly by Vertex > Edge > SketchProfile > Face, breaking ties by radial distance.
pub fn resolve_pick_patch(
    patch: &[u32],
    width: usize,
    height: usize,
    pick_radius_px: f32,
) -> Option<(TopoKind, u32)> {
    let cx = (width as f32 - 1.0) * 0.5;
    let cy = (height as f32 - 1.0) * 0.5;
    let r2_max = pick_radius_px * pick_radius_px;
    let mut best: Option<(u8, f32, TopoKind, u32)> = None;

    for y in 0..height {
        for x in 0..width {
            let raw = patch[y * width + x];
            if raw == 0 {
                continue;
            }
            let dx = x as f32 - cx;
            let dy = y as f32 - cy;
            let d2 = dx * dx + dy * dy;
            if d2 > r2_max {
                continue;
            }
            let (kind, id) = unpack_pick_id(raw);
            let prio = topo_priority(kind);
            if prio == 0 {
                continue;
            }
            let better = match best {
                None => true,
                Some((bp, bd2, _, _)) => prio > bp || (prio == bp && d2 < bd2),
            };
            if better {
                best = Some((prio, d2, kind, id));
            }
        }
    }
    best.map(|(_, _, k, id)| (k, id))
}

pub struct CadRenderer {
    pub width: u32,
    pub height: u32,
    surface_format: wgpu::TextureFormat,
    camera_buf: wgpu::Buffer,
    camera_bg: wgpu::BindGroup,
    hud_buf: wgpu::Buffer,
    hud_bg: wgpu::BindGroup,
    hud_quad_vb: wgpu::Buffer,
    solid_pipeline: wgpu::RenderPipeline,
    edge_pipeline: wgpu::RenderPipeline,
    grid_pipeline: wgpu::RenderPipeline,
    gtao_bgl: wgpu::BindGroupLayout,
    gtao_sampler: wgpu::Sampler,
    gtao_bg: wgpu::BindGroup,
    gtao_pipeline: wgpu::RenderPipeline,
    hud_pipeline: wgpu::RenderPipeline,
    pick_solid_pipeline: wgpu::RenderPipeline,
    pick_edge_pipeline: wgpu::RenderPipeline,
    pick_vertex_pipeline: wgpu::RenderPipeline,
    msaa_color_view: wgpu::TextureView,
    scene_color_view: wgpu::TextureView,
    msaa_depth_view: wgpu::TextureView,
    pick_depth_view: wgpu::TextureView,
    pick_tex: wgpu::Texture,
    pick_view: wgpu::TextureView,
    solid_vb: Option<wgpu::Buffer>,
    solid_ib: Option<wgpu::Buffer>,
    solid_index_count: u32,
    edge_vb: Option<wgpu::Buffer>,
    edge_vertex_count: u32,
    edge_ribbon_vb: Option<wgpu::Buffer>,
    edge_ribbon_count: u32,
    pick_vert_vb: Option<wgpu::Buffer>,
    pick_vert_count: u32,
}

impl CadRenderer {
    pub fn new(device: &wgpu::Device, surface_format: wgpu::TextureFormat, width: u32, height: u32) -> Self {
        let w = width.max(1);
        let h = height.max(1);

        let initial_cam = OrbitCamera::default().uniform(w as f64 / h as f64, 0);
        let camera_buf = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
            label: Some("camera-uniform"),
            contents: bytemuck::bytes_of(&initial_cam),
            usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
        });

        let cam_bgl = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: Some("camera-bgl"),
            entries: &[wgpu::BindGroupLayoutEntry {
                binding: 0,
                visibility: wgpu::ShaderStages::VERTEX_FRAGMENT,
                ty: wgpu::BindingType::Buffer {
                    ty: wgpu::BufferBindingType::Uniform,
                    has_dynamic_offset: false,
                    min_binding_size: None,
                },
                count: None,
            }],
        });

        let camera_bg = device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: Some("camera-bg"),
            layout: &cam_bgl,
            entries: &[wgpu::BindGroupEntry { binding: 0, resource: camera_buf.as_entire_binding() }],
        });

        let layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: Some("cad-pipeline-layout"),
            bind_group_layouts: &[&cam_bgl],
            push_constant_ranges: &[],
        });

        let solid_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("studio-pbr-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/studio_pbr.wgsl").into()),
        });
        let edge_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("analytical-edges-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/analytical_edges.wgsl").into()),
        });
        let grid_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("infinite-grid-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/infinite_grid.wgsl").into()),
        });
        let pick_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("pick-id-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/pick_id.wgsl").into()),
        });

        let solid_vbl = wgpu::VertexBufferLayout {
            array_stride: std::mem::size_of::<RawSolidVertex>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &[
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 0, shader_location: 0 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 12, shader_location: 1 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 24, shader_location: 2 },
            ],
        };

        let pick_solid_vbl = wgpu::VertexBufferLayout {
            array_stride: std::mem::size_of::<RawSolidVertex>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &[
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 0, shader_location: 0 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 24, shader_location: 1 },
            ],
        };

        let edge_vbl = wgpu::VertexBufferLayout {
            array_stride: std::mem::size_of::<RawEdgeVertex>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &[
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 0, shader_location: 0 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 12, shader_location: 1 },
            ],
        };

        let edge_ribbon_vbl = wgpu::VertexBufferLayout {
            array_stride: std::mem::size_of::<RawEdgeRibbonVertex>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &[
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 0, shader_location: 0 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 12, shader_location: 1 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x2, offset: 24, shader_location: 2 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 32, shader_location: 3 },
            ],
        };

        let pick_vert_vbl = wgpu::VertexBufferLayout {
            array_stride: std::mem::size_of::<RawPickVertQuad>() as wgpu::BufferAddress,
            step_mode: wgpu::VertexStepMode::Vertex,
            attributes: &[
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x3, offset: 0, shader_location: 0 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x2, offset: 12, shader_location: 1 },
                wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 20, shader_location: 2 },
            ],
        };

        let msaa_state = wgpu::MultisampleState {
            count: MSAA_SAMPLES,
            mask: !0,
            alpha_to_coverage_enabled: false,
        };

        let depth_state = Some(wgpu::DepthStencilState {
            format: wgpu::TextureFormat::Depth32Float,
            depth_write_enabled: true,
            depth_compare: wgpu::CompareFunction::LessEqual,
            stencil: wgpu::StencilState::default(),
            bias: wgpu::DepthBiasState::default(),
        });

        let depth_readonly_state = Some(wgpu::DepthStencilState {
            format: wgpu::TextureFormat::Depth32Float,
            depth_write_enabled: false,
            depth_compare: wgpu::CompareFunction::LessEqual,
            stencil: wgpu::StencilState::default(),
            bias: wgpu::DepthBiasState::default(),
        });

        let solid_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("solid-pbr-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &solid_shader,
                entry_point: "vs_main",
                buffers: &[solid_vbl],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &solid_shader,
                entry_point: "fs_main",
                targets: &[Some(wgpu::ColorTargetState {
                    format: surface_format,
                    blend: Some(wgpu::BlendState::REPLACE),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleList,
                cull_mode: Some(wgpu::Face::Back),
                ..Default::default()
            },
            depth_stencil: depth_state.clone(),
            multisample: msaa_state,
            multiview: None,
            cache: None,
        });

        let edge_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("analytical-edge-ribbon-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &edge_shader,
                entry_point: "vs_edge",
                buffers: &[edge_ribbon_vbl],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &edge_shader,
                entry_point: "fs_edge",
                targets: &[Some(wgpu::ColorTargetState {
                    format: surface_format,
                    blend: Some(wgpu::BlendState::ALPHA_BLENDING),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleList,
                ..Default::default()
            },
            depth_stencil: depth_readonly_state.clone(),
            multisample: msaa_state,
            multiview: None,
            cache: None,
        });

        let grid_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("infinite-grid-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &grid_shader,
                entry_point: "vs_grid",
                buffers: &[],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &grid_shader,
                entry_point: "fs_grid",
                targets: &[Some(wgpu::ColorTargetState {
                    format: surface_format,
                    blend: Some(wgpu::BlendState::ALPHA_BLENDING),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState::default(),
            depth_stencil: depth_readonly_state,
            multisample: msaa_state,
            multiview: None,
            cache: None,
        });

        let pick_solid_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("pick-solid-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &pick_shader,
                entry_point: "vs_pick",
                buffers: &[pick_solid_vbl],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &pick_shader,
                entry_point: "fs_pick",
                targets: &[Some(wgpu::ColorTargetState {
                    format: wgpu::TextureFormat::R32Uint,
                    blend: None,
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleList,
                cull_mode: Some(wgpu::Face::Back),
                ..Default::default()
            },
            depth_stencil: depth_state.clone(),
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        let pick_edge_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("pick-edge-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &pick_shader,
                entry_point: "vs_pick",
                buffers: &[edge_vbl],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &pick_shader,
                entry_point: "fs_pick",
                targets: &[Some(wgpu::ColorTargetState {
                    format: wgpu::TextureFormat::R32Uint,
                    blend: None,
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::LineList,
                ..Default::default()
            },
            depth_stencil: depth_state.clone(),
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        let pick_vertex_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("pick-vertex-midpoint-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &pick_shader,
                entry_point: "vs_pick_vertex",
                buffers: &[pick_vert_vbl],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &pick_shader,
                entry_point: "fs_pick",
                targets: &[Some(wgpu::ColorTargetState {
                    format: wgpu::TextureFormat::R32Uint,
                    blend: None,
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleList,
                ..Default::default()
            },
            depth_stencil: depth_state,
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        let (msaa_color_view, scene_color_view, msaa_depth_view, pick_depth_view, pick_tex, pick_view) =
            create_attachments(device, surface_format, w, h);

        // 2-Pass Depth-Texture GTAO/SSAO Composite Pipeline (reads 4x MSAA depth)
        let gtao_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("gtao-composite-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/gtao_composite.wgsl").into()),
        });
        let gtao_bgl = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: Some("gtao-bgl"),
            entries: &[
                wgpu::BindGroupLayoutEntry {
                    binding: 0,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Texture {
                        sample_type: wgpu::TextureSampleType::Float { filterable: true },
                        view_dimension: wgpu::TextureViewDimension::D2,
                        multisampled: false,
                    },
                    count: None,
                },
                wgpu::BindGroupLayoutEntry {
                    binding: 1,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Texture {
                        sample_type: wgpu::TextureSampleType::Depth,
                        view_dimension: wgpu::TextureViewDimension::D2,
                        multisampled: true,
                    },
                    count: None,
                },
                wgpu::BindGroupLayoutEntry {
                    binding: 2,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Sampler(wgpu::SamplerBindingType::Filtering),
                    count: None,
                },
            ],
        });
        let gtao_sampler = device.create_sampler(&wgpu::SamplerDescriptor {
            label: Some("gtao-sampler"),
            mag_filter: wgpu::FilterMode::Linear,
            min_filter: wgpu::FilterMode::Linear,
            ..Default::default()
        });
        let gtao_bg = create_gtao_bg(device, &gtao_bgl, &scene_color_view, &msaa_depth_view, &gtao_sampler);
        let gtao_layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: Some("gtao-layout"),
            bind_group_layouts: &[&gtao_bgl],
            push_constant_ranges: &[],
        });
        let gtao_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("gtao-composite-pipeline"),
            layout: Some(&gtao_layout),
            vertex: wgpu::VertexState {
                module: &gtao_shader,
                entry_point: "vs_main",
                buffers: &[],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &gtao_shader,
                entry_point: "fs_main",
                targets: &[Some(wgpu::ColorTargetState {
                    format: surface_format,
                    blend: None,
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState::default(),
            depth_stencil: None,
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        // Native GPU SDF Rounded-Rect Floating HUD Capsule Overlay Pipeline
        let hud_shader = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("hud-overlay-wgsl"),
            source: wgpu::ShaderSource::Wgsl(include_str!("shaders/hud_overlay.wgsl").into()),
        });
        let hud_buf = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
            label: Some("hud-uniform"),
            contents: bytemuck::bytes_of(&HudUniform { viewport: [w as f32, h as f32], _pad: [0.0, 0.0] }),
            usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
        });
        let hud_bgl = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: Some("hud-bgl"),
            entries: &[wgpu::BindGroupLayoutEntry {
                binding: 0,
                visibility: wgpu::ShaderStages::VERTEX,
                ty: wgpu::BindingType::Buffer {
                    ty: wgpu::BufferBindingType::Uniform,
                    has_dynamic_offset: false,
                    min_binding_size: None,
                },
                count: None,
            }],
        });
        let hud_bg = device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: Some("hud-bg"),
            layout: &hud_bgl,
            entries: &[wgpu::BindGroupEntry { binding: 0, resource: hud_buf.as_entire_binding() }],
        });
        let hud_quad: [[f32; 2]; 6] = [
            [0.0, 0.0], [1.0, 0.0], [1.0, 1.0],
            [0.0, 0.0], [1.0, 1.0], [0.0, 1.0],
        ];
        let hud_quad_vb = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
            label: Some("hud-quad-vb"),
            contents: bytemuck::cast_slice(&hud_quad),
            usage: wgpu::BufferUsages::VERTEX,
        });
        let hud_layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: Some("hud-layout"),
            bind_group_layouts: &[&hud_bgl],
            push_constant_ranges: &[],
        });
        let hud_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("hud-overlay-pipeline"),
            layout: Some(&hud_layout),
            vertex: wgpu::VertexState {
                module: &hud_shader,
                entry_point: "vs_main",
                buffers: &[
                    wgpu::VertexBufferLayout {
                        array_stride: 8,
                        step_mode: wgpu::VertexStepMode::Vertex,
                        attributes: &[wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x2, offset: 0, shader_location: 0 }],
                    },
                    wgpu::VertexBufferLayout {
                        array_stride: std::mem::size_of::<HudCapsule>() as wgpu::BufferAddress,
                        step_mode: wgpu::VertexStepMode::Instance,
                        attributes: &[
                            wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x4, offset: 0, shader_location: 1 },
                            wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x4, offset: 16, shader_location: 2 },
                            wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32x4, offset: 32, shader_location: 3 },
                            wgpu::VertexAttribute { format: wgpu::VertexFormat::Float32, offset: 48, shader_location: 4 },
                            wgpu::VertexAttribute { format: wgpu::VertexFormat::Uint32, offset: 52, shader_location: 5 },
                        ],
                    },
                ],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            },
            fragment: Some(wgpu::FragmentState {
                module: &hud_shader,
                entry_point: "fs_main",
                targets: &[Some(wgpu::ColorTargetState {
                    format: surface_format,
                    blend: Some(wgpu::BlendState::ALPHA_BLENDING),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
                compilation_options: wgpu::PipelineCompilationOptions::default(),
            }),
            primitive: wgpu::PrimitiveState::default(),
            depth_stencil: None,
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        Self {
            width: w,
            height: h,
            surface_format,
            camera_buf,
            camera_bg,
            hud_buf,
            hud_bg,
            hud_quad_vb,
            solid_pipeline,
            edge_pipeline,
            grid_pipeline,
            gtao_bgl,
            gtao_sampler,
            gtao_bg,
            gtao_pipeline,
            hud_pipeline,
            pick_solid_pipeline,
            pick_edge_pipeline,
            pick_vertex_pipeline,
            msaa_color_view,
            scene_color_view,
            msaa_depth_view,
            pick_depth_view,
            pick_tex,
            pick_view,
            solid_vb: None,
            solid_ib: None,
            solid_index_count: 0,
            edge_vb: None,
            edge_vertex_count: 0,
            edge_ribbon_vb: None,
            edge_ribbon_count: 0,
            pick_vert_vb: None,
            pick_vert_count: 0,
        }
    }

    pub fn resize(&mut self, device: &wgpu::Device, width: u32, height: u32) {
        self.width = width.max(1);
        self.height = height.max(1);
        let (mcv, scv, mdv, pdv, pt, pv) = create_attachments(device, self.surface_format, self.width, self.height);
        self.msaa_color_view = mcv;
        self.scene_color_view = scv;
        self.msaa_depth_view = mdv;
        self.pick_depth_view = pdv;
        self.pick_tex = pt;
        self.pick_view = pv;
        self.gtao_bg = create_gtao_bg(device, &self.gtao_bgl, &self.scene_color_view, &self.msaa_depth_view, &self.gtao_sampler);
    }

    pub fn upload_meshes(&mut self, device: &wgpu::Device, meshes: &[TessellatedBody]) {
        let mut solid_verts = Vec::new();
        let mut solid_indices = Vec::new();
        let mut edge_verts = Vec::new();
        let mut edge_ribbons = Vec::new();
        let mut pick_vquads = Vec::new();

        for m in meshes {
            let base = solid_verts.len() as u32;
            for v in &m.vertices {
                solid_verts.push(RawSolidVertex {
                    position: v.position,
                    normal: v.normal,
                    pick_id: v.pick_id,
                });
            }
            for &idx in &m.triangle_indices {
                solid_indices.push(base + idx);
            }
            for e in &m.edge_line_vertices {
                edge_verts.push(RawEdgeVertex { position: e.position, pick_id: e.pick_id });
            }
        }

        // Expand B-Rep edges into analytic SDF vector ribbons (6 verts / segment) + Vertex/Midpoint pick quads
        const RIB_CORNERS: [[f32; 2]; 6] = [[0.0, -1.0], [1.0, -1.0], [1.0, 1.0], [0.0, -1.0], [1.0, 1.0], [0.0, 1.0]];
        const QUAD_CORNERS: [[f32; 2]; 6] = [[-1.0, -1.0], [1.0, -1.0], [1.0, 1.0], [-1.0, -1.0], [1.0, 1.0], [-1.0, 1.0]];
        let mut seen_pts: std::collections::HashSet<(i32, i32, i32)> = std::collections::HashSet::new();
        let mut vid_counter: u32 = 1;
        for pair in edge_verts.chunks_exact(2) {
            let (a, b) = (pair[0], pair[1]);
            for c in RIB_CORNERS {
                edge_ribbons.push(RawEdgeRibbonVertex {
                    pos_a: a.position,
                    pos_b: b.position,
                    corner: c,
                    pick_id: a.pick_id,
                });
            }
            let mid = [
                0.5 * (a.position[0] + b.position[0]),
                0.5 * (a.position[1] + b.position[1]),
                0.5 * (a.position[2] + b.position[2]),
            ];
            for pt in [a.position, b.position, mid] {
                let key = ((pt[0] * 100.0) as i32, (pt[1] * 100.0) as i32, (pt[2] * 100.0) as i32);
                if seen_pts.insert(key) {
                    let pid = pack_pick_id(TopoKind::Vertex, vid_counter);
                    vid_counter += 1;
                    for c in QUAD_CORNERS {
                        pick_vquads.push(RawPickVertQuad { pos: pt, corner: c, pick_id: pid });
                    }
                }
            }
        }

        self.solid_index_count = solid_indices.len() as u32;
        self.edge_vertex_count = edge_verts.len() as u32;
        self.edge_ribbon_count = edge_ribbons.len() as u32;
        self.pick_vert_count = pick_vquads.len() as u32;

        self.solid_vb = if solid_verts.is_empty() {
            None
        } else {
            Some(device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("solid-vb"),
                contents: bytemuck::cast_slice(&solid_verts),
                usage: wgpu::BufferUsages::VERTEX,
            }))
        };
        self.solid_ib = if solid_indices.is_empty() {
            None
        } else {
            Some(device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("solid-ib"),
                contents: bytemuck::cast_slice(&solid_indices),
                usage: wgpu::BufferUsages::INDEX,
            }))
        };
        self.edge_vb = if edge_verts.is_empty() {
            None
        } else {
            Some(device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("edge-vb"),
                contents: bytemuck::cast_slice(&edge_verts),
                usage: wgpu::BufferUsages::VERTEX,
            }))
        };
        self.edge_ribbon_vb = if edge_ribbons.is_empty() {
            None
        } else {
            Some(device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("edge-ribbon-vb"),
                contents: bytemuck::cast_slice(&edge_ribbons),
                usage: wgpu::BufferUsages::VERTEX,
            }))
        };
        self.pick_vert_vb = if pick_vquads.is_empty() {
            None
        } else {
            Some(device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
                label: Some("pick-vert-vb"),
                contents: bytemuck::cast_slice(&pick_vquads),
                usage: wgpu::BufferUsages::VERTEX,
            }))
        };
    }

    pub fn default_hud_capsules(width: u32, height: u32, selected_pick_id: u32) -> Vec<HudCapsule> {
        let w = width as f32;
        let h = height as f32;
        let selected = selected_pick_id != 0;
        let accent = if selected { [0.047, 0.478, 0.420, 0.92] } else { [0.071, 0.227, 0.388, 0.90] };
        let glass = [0.97, 0.98, 0.99, 0.86];
        let bdr = [0.071, 0.227, 0.388, 0.22];
        let mut out = vec![
            // Top-left identity pill (clickable Reset ISO View)
            HudCapsule { rect_px: [16.0, 14.0, 56.0, 42.0], fill_col: glass, bdr_col: bdr, radius: 18.0, icon_id: 7 },
            // Active status dot badge next to identity cube
            HudCapsule { rect_px: [78.0, 27.0, 16.0, 16.0], fill_col: accent, bdr_col: [1.0, 1.0, 1.0, 0.5], radius: 8.0, icon_id: 0 },
        ];
        // Bottom-center Selection-Signature floating context pill bar
        let bar_w = if selected { 280.0_f32 } else { 228.0_f32 }.min(w - 32.0);
        let bar_x = (w - bar_w) * 0.5;
        let bar_y = (h - 62.0).max(70.0);
        out.push(HudCapsule { rect_px: [bar_x, bar_y, bar_w, 46.0], fill_col: glass, bdr_col: bdr, radius: 22.0, icon_id: 0 });
        let icons: &[u32] = if selected { &[1, 2, 3, 4, 6] } else { &[1, 3, 4, 5] };
        let n_btns = icons.len();
        let gap = 8.0;
        let bw = (bar_w - 16.0 - gap * (n_btns as f32 - 1.0)) / (n_btns as f32);
        for (i, &icon_id) in icons.iter().enumerate() {
            let bx = bar_x + 8.0 + i as f32 * (bw + gap);
            let fill = if i == 0 { accent } else { [0.89, 0.92, 0.96, 0.92] };
            out.push(HudCapsule { rect_px: [bx, bar_y + 7.0, bw, 32.0], fill_col: fill, bdr_col: bdr, radius: 14.0, icon_id });
        }
        out
    }

    /// Maps a click/tap coordinate against the rendered SDF HUD capsules into a semantic CAD action.
    pub fn hit_test_hud_capsule(px: f32, py: f32, width: u32, height: u32, selected_pick_id: u32) -> Option<HudAction> {
        let caps = Self::default_hud_capsules(width, height, selected_pick_id);
        let selected = selected_pick_id != 0;
        // Top-left identity pill -> ResetView
        if let Some(id_pill) = caps.first() {
            let [x, y, w, h] = id_pill.rect_px;
            if px >= x && px <= x + w && py >= y && py <= y + h {
                return Some(HudAction::ResetView);
            }
        }
        // Bottom context bar buttons start at index 3
        let actions: &[HudAction] = if selected {
            &[HudAction::PushPlus, HudAction::PushMinus, HudAction::ToggleChamfer, HudAction::Undo, HudAction::ExportStep]
        } else {
            &[HudAction::PushPlus, HudAction::ToggleChamfer, HudAction::Undo, HudAction::Redo]
        };
        for (idx, act) in actions.iter().enumerate() {
            if let Some(c) = caps.get(3 + idx) {
                let [x, y, w, h] = c.rect_px;
                if px >= x && px <= x + w && py >= y && py <= y + h {
                    return Some(*act);
                }
            }
        }
        None
    }

    /// Renders a full 2-pass frame (Studio PBR + Edges + Grid + Depth GTAO + SDF HUD) offscreen and returns RGBA8 bytes.
    pub fn render_offscreen_rgba8(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        camera: &OrbitCamera,
        selected_pick_id: u32,
    ) -> Vec<u8> {
        let tex = device.create_texture(&wgpu::TextureDescriptor {
            label: Some("offscreen-rgba8"),
            size: wgpu::Extent3d { width: self.width, height: self.height, depth_or_array_layers: 1 },
            mip_level_count: 1,
            sample_count: 1,
            dimension: wgpu::TextureDimension::D2,
            format: self.surface_format,
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::COPY_SRC,
            view_formats: &[],
        });
        let view = tex.create_view(&wgpu::TextureViewDescriptor::default());
        self.render(device, queue, &view, camera, selected_pick_id);

        let unpadded = self.width * 4;
        let align = wgpu::COPY_BYTES_PER_ROW_ALIGNMENT;
        let padded = ((unpadded + align - 1) / align) * align;
        let readback = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("offscreen-readback"),
            size: (padded * self.height) as u64,
            usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
            mapped_at_creation: false,
        });
        let mut enc = device.create_command_encoder(&wgpu::CommandEncoderDescriptor { label: Some("offscreen-copy") });
        enc.copy_texture_to_buffer(
            wgpu::ImageCopyTexture {
                texture: &tex,
                mip_level: 0,
                origin: wgpu::Origin3d::ZERO,
                aspect: wgpu::TextureAspect::All,
            },
            wgpu::ImageCopyBuffer {
                buffer: &readback,
                layout: wgpu::ImageDataLayout {
                    offset: 0,
                    bytes_per_row: Some(padded),
                    rows_per_image: Some(self.height),
                },
            },
            wgpu::Extent3d { width: self.width, height: self.height, depth_or_array_layers: 1 },
        );
        queue.submit(std::iter::once(enc.finish()));

        let slice = readback.slice(..);
        let (tx, rx) = std::sync::mpsc::channel();
        slice.map_async(wgpu::MapMode::Read, move |res| { let _ = tx.send(res); });
        device.poll(wgpu::Maintain::Wait);
        let mut out = Vec::with_capacity((self.width * self.height * 4) as usize);
        if rx.recv().ok().and_then(|r| r.ok()).is_some() {
            let mapped = slice.get_mapped_range();
            for row in 0..self.height as usize {
                let s = row * padded as usize;
                out.extend_from_slice(&mapped[s..s + (self.width as usize * 4)]);
            }
        }
        readback.unmap();
        out
    }

    pub fn render(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        target_view: &wgpu::TextureView,
        camera: &OrbitCamera,
        selected_pick_id: u32,
    ) {
        self.render_with_clip(device, queue, target_view, camera, selected_pick_id, [0.0, 0.0, 0.0, 1.0]);
    }

    pub fn render_with_clip(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        target_view: &wgpu::TextureView,
        camera: &OrbitCamera,
        selected_pick_id: u32,
        clip_plane: [f32; 4],
    ) {
        let uniform = camera.uniform_with_viewport(
            self.width as f64 / self.height as f64,
            selected_pick_id,
            self.width as f32,
            self.height as f32,
            clip_plane,
        );
        queue.write_buffer(&self.camera_buf, 0, bytemuck::bytes_of(&uniform));
        queue.write_buffer(
            &self.hud_buf,
            0,
            bytemuck::bytes_of(&HudUniform { viewport: [self.width as f32, self.height as f32], _pad: [0.0, 0.0] }),
        );
        let hud_items = Self::default_hud_capsules(self.width, self.height, selected_pick_id);
        let hud_inst_vb = device.create_buffer_init(&wgpu::util::BufferInitDescriptor {
            label: Some("hud-instances"),
            contents: bytemuck::cast_slice(&hud_items),
            usage: wgpu::BufferUsages::VERTEX,
        });

        let mut encoder = device.create_command_encoder(&wgpu::CommandEncoderDescriptor {
            label: Some("cad-frame-encoder"),
        });

        // Pass 1: Render 4x MSAA Studio PBR + Infinite Grid + Analytic SDF Edge Ribbons -> hardware resolve to scene_color_view
        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("pass1-studio-scene-msaa4x"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &self.msaa_color_view,
                    resolve_target: Some(&self.scene_color_view),
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color { r: 0.957, g: 0.945, b: 0.918, a: 1.0 }),
                        store: wgpu::StoreOp::Discard,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.msaa_depth_view,
                    depth_ops: Some(wgpu::Operations {
                        load: wgpu::LoadOp::Clear(1.0),
                        store: wgpu::StoreOp::Store,
                    }),
                    stencil_ops: None,
                }),
                timestamp_writes: None,
                occlusion_query_set: None,
            });

            if let (Some(vb), Some(ib)) = (&self.solid_vb, &self.solid_ib) {
                pass.set_pipeline(&self.solid_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, vb.slice(..));
                pass.set_index_buffer(ib.slice(..), wgpu::IndexFormat::Uint32);
                pass.draw_indexed(0..self.solid_index_count, 0, 0..1);
            }
            pass.set_pipeline(&self.grid_pipeline);
            pass.set_bind_group(0, &self.camera_bg, &[]);
            pass.draw(0..6, 0..1);
            if let Some(rvb) = &self.edge_ribbon_vb {
                pass.set_pipeline(&self.edge_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, rvb.slice(..));
                pass.draw(0..self.edge_ribbon_count, 0..1);
            }
        }

        // Pass 2: 12-Tap Depth-Texture GTAO/SSAO Composite + Native GPU SDF Floating HUD Overlay
        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("pass2-gtao-and-hud"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: target_view,
                    resolve_target: None,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color { r: 0.957, g: 0.945, b: 0.918, a: 1.0 }),
                        store: wgpu::StoreOp::Store,
                    },
                })],
                depth_stencil_attachment: None,
                timestamp_writes: None,
                occlusion_query_set: None,
            });

            pass.set_pipeline(&self.gtao_pipeline);
            pass.set_bind_group(0, &self.gtao_bg, &[]);
            pass.draw(0..3, 0..1);

            pass.set_pipeline(&self.hud_pipeline);
            pass.set_bind_group(0, &self.hud_bg, &[]);
            pass.set_vertex_buffer(0, self.hud_quad_vb.slice(..));
            pass.set_vertex_buffer(1, hud_inst_vb.slice(..));
            pass.draw(0..6, 0..hud_items.len() as u32);
        }

        queue.submit(std::iter::once(encoder.finish()));
    }

    /// Executes an offscreen R32Uint pick pass and reads back a padded patch around (px, py).
    pub fn pick_at(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        camera: &OrbitCamera,
        px: u32,
        py: u32,
        radius_px: u32,
    ) -> Option<(TopoKind, u32)> {
        if px >= self.width || py >= self.height {
            return None;
        }
        let uniform = camera.uniform_with_viewport(
            self.width as f64 / self.height as f64,
            0,
            self.width as f32,
            self.height as f32,
            [0.0, 0.0, 0.0, 1.0],
        );
        queue.write_buffer(&self.camera_buf, 0, bytemuck::bytes_of(&uniform));

        let mut encoder = device.create_command_encoder(&wgpu::CommandEncoderDescriptor {
            label: Some("cad-pick-encoder"),
        });

        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("r32uint-pick-pass"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &self.pick_view,
                    resolve_target: None,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color::TRANSPARENT),
                        store: wgpu::StoreOp::Store,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.pick_depth_view,
                    depth_ops: Some(wgpu::Operations {
                        load: wgpu::LoadOp::Clear(1.0),
                        store: wgpu::StoreOp::Store,
                    }),
                    stencil_ops: None,
                }),
                timestamp_writes: None,
                occlusion_query_set: None,
            });

            if let (Some(vb), Some(ib)) = (&self.solid_vb, &self.solid_ib) {
                pass.set_pipeline(&self.pick_solid_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, vb.slice(..));
                pass.set_index_buffer(ib.slice(..), wgpu::IndexFormat::Uint32);
                pass.draw_indexed(0..self.solid_index_count, 0, 0..1);
            }
            if let Some(evb) = &self.edge_vb {
                pass.set_pipeline(&self.pick_edge_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, evb.slice(..));
                pass.draw(0..self.edge_vertex_count, 0..1);
            }
            if let Some(vvb) = &self.pick_vert_vb {
                pass.set_pipeline(&self.pick_vertex_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, vvb.slice(..));
                pass.draw(0..self.pick_vert_count, 0..1);
            }
        }

        let x0 = px.saturating_sub(radius_px);
        let y0 = py.saturating_sub(radius_px);
        let x1 = (px + radius_px + 1).min(self.width);
        let y1 = (py + radius_px + 1).min(self.height);
        let pw = (x1 - x0).max(1);
        let ph = (y1 - y0).max(1);

        // wgpu requires copy bytes_per_row aligned to COPY_BYTES_PER_ROW_ALIGNMENT (256 bytes)
        let unpadded = pw * 4;
        let align = wgpu::COPY_BYTES_PER_ROW_ALIGNMENT;
        let padded = ((unpadded + align - 1) / align) * align;

        let readback = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("pick-readback"),
            size: (padded * ph) as u64,
            usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
            mapped_at_creation: false,
        });

        encoder.copy_texture_to_buffer(
            wgpu::ImageCopyTexture {
                texture: &self.pick_tex,
                mip_level: 0,
                origin: wgpu::Origin3d { x: x0, y: y0, z: 0 },
                aspect: wgpu::TextureAspect::All,
            },
            wgpu::ImageCopyBuffer {
                buffer: &readback,
                layout: wgpu::ImageDataLayout {
                    offset: 0,
                    bytes_per_row: Some(padded),
                    rows_per_image: Some(ph),
                },
            },
            wgpu::Extent3d { width: pw, height: ph, depth_or_array_layers: 1 },
        );

        queue.submit(std::iter::once(encoder.finish()));

        let slice = readback.slice(..);
        let (tx, rx) = std::sync::mpsc::channel();
        slice.map_async(wgpu::MapMode::Read, move |res| {
            let _ = tx.send(res);
        });
        device.poll(wgpu::Maintain::Wait);
        if rx.recv().ok().and_then(|r| r.ok()).is_none() {
            return None;
        }

        let mapped = slice.get_mapped_range();
        let mut patch = Vec::with_capacity((pw * ph) as usize);
        for row in 0..ph as usize {
            let start = row * padded as usize;
            let row_u32: &[u32] = bytemuck::cast_slice(&mapped[start..start + (pw as usize * 4)]);
            patch.extend_from_slice(row_u32);
        }
        drop(mapped);
        readback.unmap();

        resolve_pick_patch(&patch, pw as usize, ph as usize, radius_px as f32)
    }
}

fn create_gtao_bg(
    device: &wgpu::Device,
    layout: &wgpu::BindGroupLayout,
    scene_color_view: &wgpu::TextureView,
    depth_view: &wgpu::TextureView,
    sampler: &wgpu::Sampler,
) -> wgpu::BindGroup {
    device.create_bind_group(&wgpu::BindGroupDescriptor {
        label: Some("gtao-bg"),
        layout,
        entries: &[
            wgpu::BindGroupEntry { binding: 0, resource: wgpu::BindingResource::TextureView(scene_color_view) },
            wgpu::BindGroupEntry { binding: 1, resource: wgpu::BindingResource::TextureView(depth_view) },
            wgpu::BindGroupEntry { binding: 2, resource: wgpu::BindingResource::Sampler(sampler) },
        ],
    })
}

fn create_attachments(
    device: &wgpu::Device,
    surface_format: wgpu::TextureFormat,
    width: u32,
    height: u32,
) -> (
    wgpu::TextureView,
    wgpu::TextureView,
    wgpu::TextureView,
    wgpu::TextureView,
    wgpu::Texture,
    wgpu::TextureView,
) {
    let size = wgpu::Extent3d { width, height, depth_or_array_layers: 1 };
    let msaa_color_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-msaa4x-color"),
        size,
        mip_level_count: 1,
        sample_count: MSAA_SAMPLES,
        dimension: wgpu::TextureDimension::D2,
        format: surface_format,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
        view_formats: &[],
    });
    let scene_color_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-scene-color"),
        size,
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: surface_format,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::TEXTURE_BINDING,
        view_formats: &[],
    });
    let msaa_depth_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-msaa4x-depth"),
        size,
        mip_level_count: 1,
        sample_count: MSAA_SAMPLES,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu::TextureFormat::Depth32Float,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::TEXTURE_BINDING,
        view_formats: &[],
    });
    let pick_depth_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-pick-depth"),
        size,
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu::TextureFormat::Depth32Float,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
        view_formats: &[],
    });
    let pick_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-pick-r32uint"),
        size,
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu::TextureFormat::R32Uint,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::COPY_SRC,
        view_formats: &[],
    });
    let pick_view = pick_tex.create_view(&wgpu::TextureViewDescriptor::default());
    (
        msaa_color_tex.create_view(&wgpu::TextureViewDescriptor::default()),
        scene_color_tex.create_view(&wgpu::TextureViewDescriptor::default()),
        msaa_depth_tex.create_view(&wgpu::TextureViewDescriptor::default()),
        pick_depth_tex.create_view(&wgpu::TextureViewDescriptor::default()),
        pick_tex,
        pick_view,
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use cad_brep::pack_pick_id;

    #[test]
    fn test_pick_patch_hierarchy() {
        let mut patch = vec![pack_pick_id(TopoKind::Face, 2); 25];
        patch[12] = pack_pick_id(TopoKind::Edge, 7);
        patch[13] = pack_pick_id(TopoKind::Vertex, 3);
        assert_eq!(resolve_pick_patch(&patch, 5, 5, 2.5), Some((TopoKind::Vertex, 3)));
    }

    #[test]
    fn test_gpu_hud_capsule_layout() {
        let idle = CadRenderer::default_hud_capsules(1280, 720, 0);
        let sel = CadRenderer::default_hud_capsules(1280, 720, pack_pick_id(TopoKind::Edge, 4));
        assert!(idle.len() >= 6 && sel.len() > idle.len());
        for c in &sel {
            assert!(c.rect_px[0] >= 0.0 && c.rect_px[1] >= 0.0);
            assert!(c.rect_px[0] + c.rect_px[2] <= 1280.0);
        }
        // Hit-testing interactive SDF HUD capsules
        let b0 = sel[3].rect_px;
        assert_eq!(
            CadRenderer::hit_test_hud_capsule(b0[0] + b0[2] * 0.5, b0[1] + b0[3] * 0.5, 1280, 720, pack_pick_id(TopoKind::Edge, 4)),
            Some(HudAction::PushPlus)
        );
        assert_eq!(CadRenderer::hit_test_hud_capsule(640.0, 360.0, 1280, 720, 0), None);
    }

    #[test]
    fn test_headless_wgpu_render_parity() {
        use cad_brep::{fillet_polygon_corners, AnalyticRustKernel, GeometryKernel, ThroughHoleSpec};
        use cad_math::Vec2;

        let require_parity = std::env::var("TCAD_REQUIRE_GPU_PARITY").map(|v| v == "1").unwrap_or(false);
        let instance = wgpu::Instance::new(wgpu::InstanceDescriptor {
            backends: if require_parity { wgpu::Backends::VULKAN | wgpu::Backends::DX12 | wgpu::Backends::METAL } else { wgpu::Backends::all() },
            ..Default::default()
        });
        let adapter = pollster::block_on(instance.request_adapter(&wgpu::RequestAdapterOptions {
            power_preference: wgpu::PowerPreference::LowPower,
            compatible_surface: None,
            force_fallback_adapter: false,
        }))
        .or_else(|| {
            pollster::block_on(instance.request_adapter(&wgpu::RequestAdapterOptions {
                power_preference: wgpu::PowerPreference::LowPower,
                compatible_surface: None,
                force_fallback_adapter: true,
            }))
        });
        let Some(adapter) = adapter else {
            assert!(!require_parity, "TCAD_REQUIRE_GPU_PARITY=1 set, but no hardware or Mesa lavapipe/WARP wgpu adapter was found!");
            eprintln!("[SKIP] No hardware or software wgpu adapter available");
            return;
        };
        let (device, queue) = pollster::block_on(adapter.request_device(
            &wgpu::DeviceDescriptor {
                label: Some("headless-parity-device"),
                required_features: wgpu::Features::empty(),
                required_limits: wgpu::Limits::downlevel_webgl2_defaults().using_resolution(adapter.limits()),
                memory_hints: wgpu::MemoryHints::default(),
            },
            None,
        ))
        .expect("request headless wgpu device");

        let kernel = AnalyticRustKernel;
        let poly = vec![Vec2::new(0.0, 0.0), Vec2::new(50.0, 0.0), Vec2::new(50.0, 30.0), Vec2::new(0.0, 30.0)];
        let segs = fillet_polygon_corners(&poly, &[(0, 4.0), (1, 4.0), (2, 4.0), (3, 4.0)], false).expect("fillet");
        let holes = vec![ThroughHoleSpec { id: 1, center: Vec2::new(25.0, 15.0), radius: 5.0 }];
        let solid = kernel.build_extruded_part(1, &segs, &holes, 14.0).expect("plate");
        let mesh = kernel.tessellate(&solid, 0.05);

        let mut renderer = CadRenderer::new(&device, wgpu::TextureFormat::Rgba8UnormSrgb, 320, 200);
        renderer.upload_meshes(&device, &[mesh]);

        let cam = OrbitCamera::default();
        let rgba = renderer.render_offscreen_rgba8(&device, &queue, &cam, 0);
        assert_eq!(rgba.len(), 320 * 200 * 4);
        // Verify rendered image contains distinct shaded geometry + HUD pixels (not uniform clear)
        let mut non_bg = 0usize;
        for px in rgba.chunks_exact(4) {
            if (px[0] as i32 - 244).abs() > 14 || (px[1] as i32 - 241).abs() > 14 || (px[2] as i32 - 234).abs() > 14 {
                non_bg += 1;
            }
        }
        assert!(non_bg > 2000, "Expected >2000 shaded/HUD pixels in headless wgpu parity render, got {non_bg}");
        let hit = renderer.pick_at(&device, &queue, &cam, 160, 100, 18);
        assert!(hit.is_some(), "Expected valid R32Uint GPU pick hit at viewport center");
        eprintln!("[WGPU HEADLESS PARITY PASS] adapter='{}' non_bg_pixels={} center_pick={:?}", adapter.get_info().name, non_bg, hit);
    }
}
