use cad_brep::{unpack_pick_id, TessellatedBody, TopoKind};
use cad_math::{Mat4, Vec3};
use wgpu::util::DeviceExt;

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
pub struct CameraUniform {
    pub view_proj: [[f32; 4]; 4],
    pub inv_view_proj: [[f32; 4]; 4],
    pub eye_pos: [f32; 3],
    pub selected_pick_id: u32,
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
    camera_buf: wgpu::Buffer,
    camera_bg: wgpu::BindGroup,
    solid_pipeline: wgpu::RenderPipeline,
    edge_pipeline: wgpu::RenderPipeline,
    grid_pipeline: wgpu::RenderPipeline,
    pick_solid_pipeline: wgpu::RenderPipeline,
    pick_edge_pipeline: wgpu::RenderPipeline,
    depth_view: wgpu::TextureView,
    pick_tex: wgpu::Texture,
    pick_view: wgpu::TextureView,
    solid_vb: Option<wgpu::Buffer>,
    solid_ib: Option<wgpu::Buffer>,
    solid_index_count: u32,
    edge_vb: Option<wgpu::Buffer>,
    edge_vertex_count: u32,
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

        let depth_state = Some(wgpu::DepthStencilState {
            format: wgpu::TextureFormat::Depth32Float,
            depth_write_enabled: true,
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
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        let edge_pipeline = device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("analytical-edge-pipeline"),
            layout: Some(&layout),
            vertex: wgpu::VertexState {
                module: &edge_shader,
                entry_point: "vs_edge",
                buffers: &[edge_vbl.clone()],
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
                topology: wgpu::PrimitiveTopology::LineList,
                ..Default::default()
            },
            depth_stencil: depth_state.clone(),
            multisample: wgpu::MultisampleState::default(),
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
            depth_stencil: depth_state.clone(),
            multisample: wgpu::MultisampleState::default(),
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
            depth_stencil: depth_state,
            multisample: wgpu::MultisampleState::default(),
            multiview: None,
            cache: None,
        });

        let (depth_view, pick_tex, pick_view) = create_attachments(device, w, h);

        Self {
            width: w,
            height: h,
            camera_buf,
            camera_bg,
            solid_pipeline,
            edge_pipeline,
            grid_pipeline,
            pick_solid_pipeline,
            pick_edge_pipeline,
            depth_view,
            pick_tex,
            pick_view,
            solid_vb: None,
            solid_ib: None,
            solid_index_count: 0,
            edge_vb: None,
            edge_vertex_count: 0,
        }
    }

    pub fn resize(&mut self, device: &wgpu::Device, width: u32, height: u32) {
        self.width = width.max(1);
        self.height = height.max(1);
        let (dv, pt, pv) = create_attachments(device, self.width, self.height);
        self.depth_view = dv;
        self.pick_tex = pt;
        self.pick_view = pv;
    }

    pub fn upload_meshes(&mut self, device: &wgpu::Device, meshes: &[TessellatedBody]) {
        let mut solid_verts = Vec::new();
        let mut solid_indices = Vec::new();
        let mut edge_verts = Vec::new();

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

        self.solid_index_count = solid_indices.len() as u32;
        self.edge_vertex_count = edge_verts.len() as u32;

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
    }

    pub fn render(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        target_view: &wgpu::TextureView,
        camera: &OrbitCamera,
        selected_pick_id: u32,
    ) {
        let uniform = camera.uniform(self.width as f64 / self.height as f64, selected_pick_id);
        queue.write_buffer(&self.camera_buf, 0, bytemuck::bytes_of(&uniform));

        let mut encoder = device.create_command_encoder(&wgpu::CommandEncoderDescriptor {
            label: Some("cad-frame-encoder"),
        });

        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("main-studio-pass"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: target_view,
                    depth_slice: None,
                    resolve_target: None,
                    ops: wgpu::Operations {
                        // Warm studio off-white (#F4F1EA)
                        load: wgpu::LoadOp::Clear(wgpu::Color { r: 0.957, g: 0.945, b: 0.918, a: 1.0 }),
                        store: wgpu::StoreOp::Store,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.depth_view,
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
            if let Some(evb) = &self.edge_vb {
                pass.set_pipeline(&self.edge_pipeline);
                pass.set_bind_group(0, &self.camera_bg, &[]);
                pass.set_vertex_buffer(0, evb.slice(..));
                pass.draw(0..self.edge_vertex_count, 0..1);
            }
            pass.set_pipeline(&self.grid_pipeline);
            pass.set_bind_group(0, &self.camera_bg, &[]);
            pass.draw(0..6, 0..1);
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
        let uniform = camera.uniform(self.width as f64 / self.height as f64, 0);
        queue.write_buffer(&self.camera_buf, 0, bytemuck::bytes_of(&uniform));

        let mut encoder = device.create_command_encoder(&wgpu::CommandEncoderDescriptor {
            label: Some("cad-pick-encoder"),
        });

        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("r32uint-pick-pass"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &self.pick_view,
                    depth_slice: None,
                    resolve_target: None,
                    ops: wgpu::Operations {
                        load: wgpu::LoadOp::Clear(wgpu::Color::TRANSPARENT),
                        store: wgpu::StoreOp::Store,
                    },
                })],
                depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment {
                    view: &self.depth_view,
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

fn create_attachments(
    device: &wgpu::Device,
    width: u32,
    height: u32,
) -> (wgpu::TextureView, wgpu::Texture, wgpu::TextureView) {
    let size = wgpu::Extent3d { width, height, depth_or_array_layers: 1 };
    let depth_tex = device.create_texture(&wgpu::TextureDescriptor {
        label: Some("cad-depth"),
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
    let depth_view = depth_tex.create_view(&wgpu::TextureViewDescriptor::default());
    let pick_view = pick_tex.create_view(&wgpu::TextureViewDescriptor::default());
    (depth_view, pick_tex, pick_view)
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
}
