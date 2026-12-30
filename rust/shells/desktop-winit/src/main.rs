use std::sync::Arc;

use cad_brep::{pack_pick_id, AnalyticRustKernel, OriginTag, ThroughHoleSpec, TopoKey, TopoKind};
use cad_doc::{CadOp, DocumentEngine};
use cad_input::{filter_context_actions, CadEvent, CadInteractionFSM, SelectionSignature};
use cad_math::Vec2;
use cad_render::{CadRenderer, OrbitCamera};
use cad_solver::{Constraint, Sketch2D};
use winit::application::ApplicationHandler;
use winit::event::{ElementState, MouseButton, MouseScrollDelta, WindowEvent};
use winit::event_loop::{ActiveEventLoop, ControlFlow, EventLoop};
use winit::keyboard::{KeyCode, PhysicalKey};
use winit::window::{Window, WindowId};

struct GpuState {
    window: Arc<Window>,
    surface: wgpu::Surface<'static>,
    device: wgpu::Device,
    queue: wgpu::Queue,
    config: wgpu::SurfaceConfiguration,
    renderer: CadRenderer,
}

struct TactileCadApp {
    gpu: Option<GpuState>,
    engine: DocumentEngine<AnalyticRustKernel>,
    camera: OrbitCamera,
    fsm: CadInteractionFSM,
    selected_pick_id: u32,
    fillet_r: f64,
    dragging: bool,
    last_cursor: Option<(f64, f64)>,
    cursor_px: (f64, f64),
}

impl TactileCadApp {
    fn new() -> Self {
        let mut sk = Sketch2D::new();
        let p0 = sk.add_point(0.0, 0.0);
        let p1 = sk.add_point(50.0, 0.0);
        let p2 = sk.add_point(50.0, 30.0);
        let p3 = sk.add_point(0.0, 30.0);
        sk.add_constraint(Constraint::Fixed(p0, 0.0, 0.0));
        sk.add_constraint(Constraint::Horizontal(p0, p1));
        sk.add_constraint(Constraint::Distance(p0, p1, 50.0));
        sk.add_constraint(Constraint::Vertical(p1, p2));
        sk.add_constraint(Constraint::Distance(p1, p2, 30.0));
        sk.add_constraint(Constraint::Horizontal(p2, p3));
        sk.add_constraint(Constraint::Vertical(p3, p0));

        let mut engine = DocumentEngine::new(AnalyticRustKernel);
        let _ = engine.push_op(
            CadOp::CreatePolygonSketch { sketch_id: 1, sketch: sk, profile_loop: vec![0, 1, 2, 3] },
            0.04,
        );
        let _ = engine.push_op(CadOp::Extrude { feature_id: 1, sketch_id: 1, height_mm: 12.0 }, 0.04);
        let _ = engine.push_op(
            CadOp::FilletCorners {
                feature_id: 1,
                corner_radii: vec![(0, 5.0), (1, 5.0), (2, 5.0), (3, 5.0)],
                as_chamfer: false,
            },
            0.04,
        );
        let _ = engine.push_op(
            CadOp::AddThroughHole {
                feature_id: 1,
                hole: ThroughHoleSpec { id: 1, center: Vec2::new(25.0, 15.0), radius: 5.0 },
            },
            0.04,
        );

        Self {
            gpu: None,
            engine,
            camera: OrbitCamera::default(),
            fsm: CadInteractionFSM::default(),
            selected_pick_id: 0,
            fillet_r: 5.0,
            dragging: false,
            last_cursor: None,
            cursor_px: (0.0, 0.0),
        }
    }

    fn sync_gpu_mesh(&mut self) {
        if let Some(gpu) = &mut self.gpu {
            let snap = self.engine.latest_snapshot();
            gpu.renderer.upload_meshes(&gpu.device, &snap.meshes);
            gpu.window.request_redraw();
        }
    }
}

impl ApplicationHandler for TactileCadApp {
    fn resumed(&mut self, event_loop: &ActiveEventLoop) {
        if self.gpu.is_some() {
            return;
        }
        let attrs = Window::default_attributes()
            .with_title("TactileCAD (wgpu) - Drag: Orbit | Click: GPU Pick | Up/Down: Push/Pull | F/G: Fillet | Z/Y: Undo/Redo | S: STEP Export");
        let window = Arc::new(event_loop.create_window(attrs).expect("create window"));
        let size = window.inner_size();

        let instance = wgpu::Instance::new(wgpu::InstanceDescriptor {
            backends: wgpu::Backends::all(),
            ..Default::default()
        });
        let surface = instance.create_surface(window.clone()).expect("create surface");
        let adapter = pollster::block_on(instance.request_adapter(&wgpu::RequestAdapterOptions {
            power_preference: wgpu::PowerPreference::HighPerformance,
            compatible_surface: Some(&surface),
            force_fallback_adapter: false,
        }))
        .expect("no compatible GPU adapter");

        let (device, queue) = pollster::block_on(adapter.request_device(
            &wgpu::DeviceDescriptor {
                label: Some("tactile-cad-device"),
                required_features: wgpu::Features::empty(),
                required_limits: wgpu::Limits::downlevel_webgl2_defaults()
                    .using_resolution(adapter.limits()),
                memory_hints: wgpu::MemoryHints::default(),
            },
            None,
        ))
        .expect("request device");

        let caps = surface.get_capabilities(&adapter);
        let format = caps.formats.iter().copied().find(|f| f.is_srgb()).unwrap_or(caps.formats[0]);
        let config = wgpu::SurfaceConfiguration {
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
            format,
            width: size.width.max(1),
            height: size.height.max(1),
            present_mode: wgpu::PresentMode::AutoVsync,
            alpha_mode: caps.alpha_modes[0],
            view_formats: vec![],
            desired_maximum_frame_latency: 2,
        };
        surface.configure(&device, &config);

        let mut renderer = CadRenderer::new(&device, format, config.width, config.height);
        renderer.upload_meshes(&device, &self.engine.latest_snapshot().meshes);

        self.gpu = Some(GpuState { window, surface, device, queue, config, renderer });
    }

    fn window_event(&mut self, event_loop: &ActiveEventLoop, _id: WindowId, event: WindowEvent) {
        match event {
            WindowEvent::CloseRequested => event_loop.exit(),
            WindowEvent::Resized(new_size) => {
                if let Some(gpu) = &mut self.gpu {
                    gpu.config.width = new_size.width.max(1);
                    gpu.config.height = new_size.height.max(1);
                    gpu.surface.configure(&gpu.device, &gpu.config);
                    gpu.renderer.resize(&gpu.device, gpu.config.width, gpu.config.height);
                    gpu.window.request_redraw();
                }
            }
            WindowEvent::CursorMoved { position, .. } => {
                self.cursor_px = (position.x, position.y);
                if self.dragging {
                    if let Some((lx, ly)) = self.last_cursor {
                        self.camera.orbit(position.x - lx, position.y - ly);
                        if let Some(gpu) = &self.gpu {
                            gpu.window.request_redraw();
                        }
                    }
                    self.last_cursor = Some((position.x, position.y));
                }
            }
            WindowEvent::MouseInput { state, button: MouseButton::Left, .. } => match state {
                ElementState::Pressed => {
                    self.dragging = true;
                    self.last_cursor = Some(self.cursor_px);
                }
                ElementState::Released => {
                    self.dragging = false;
                    self.last_cursor = None;
                }
            },
            WindowEvent::MouseInput { state: ElementState::Pressed, button: MouseButton::Right, .. } => {
                if let Some(gpu) = &self.gpu {
                    let hit = gpu.renderer.pick_at(
                        &gpu.device,
                        &gpu.queue,
                        &self.camera,
                        self.cursor_px.0.max(0.0) as u32,
                        self.cursor_px.1.max(0.0) as u32,
                        10,
                    );
                    if let Some((kind, id)) = hit {
                        self.selected_pick_id = pack_pick_id(kind, id);
                        let tick = self.fsm.dispatch(CadEvent::TapHit);
                        let actions = filter_context_actions(SelectionSignature {
                            count: 1,
                            primary_kind: kind,
                            is_coplanar: false,
                        });
                        eprintln!("GPU Pick -> ({kind:?}, #{id}) | State={:?} | Haptic={tick:?} | Actions={actions:?}", self.fsm.state);
                    } else {
                        self.selected_pick_id = 0;
                        let _ = self.fsm.dispatch(CadEvent::TapEmptyCanvas);
                        eprintln!("GPU Pick -> Empty Canvas | State={:?}", self.fsm.state);
                    }
                    gpu.window.request_redraw();
                }
            }
            WindowEvent::MouseWheel { delta, .. } => {
                let dy = match delta {
                    MouseScrollDelta::LineDelta(_, y) => y as f64,
                    MouseScrollDelta::PixelDelta(p) => p.y * 0.05,
                };
                self.camera.zoom(if dy > 0.0 { 0.90 } else { 1.11 });
                if let Some(gpu) = &self.gpu {
                    gpu.window.request_redraw();
                }
            }
            WindowEvent::KeyboardInput { event, .. } if event.state == ElementState::Pressed => {
                let top_key = TopoKey { feature_id: 1, kind: TopoKind::Face, origin: OriginTag::CapTop };
                match event.physical_key {
                    PhysicalKey::Code(KeyCode::ArrowUp) => {
                        let _ = self.engine.push_op(
                            CadOp::DirectPushFace { target_face: top_key, delta_height_mm: 2.0 },
                            0.04,
                        );
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::ArrowDown) => {
                        let _ = self.engine.push_op(
                            CadOp::DirectPushFace { target_face: top_key, delta_height_mm: -2.0 },
                            0.04,
                        );
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::KeyF) => {
                        self.fillet_r = (self.fillet_r + 1.0).min(12.0);
                        let r = self.fillet_r;
                        let _ = self.engine.push_op(
                            CadOp::FilletCorners {
                                feature_id: 1,
                                corner_radii: vec![(0, r), (1, r), (2, r), (3, r)],
                                as_chamfer: false,
                            },
                            0.04,
                        );
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::KeyG) => {
                        self.fillet_r = (self.fillet_r - 1.0).max(0.0);
                        let r = self.fillet_r;
                        let _ = self.engine.push_op(
                            CadOp::FilletCorners {
                                feature_id: 1,
                                corner_radii: vec![(0, r), (1, r), (2, r), (3, r)],
                                as_chamfer: false,
                            },
                            0.04,
                        );
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::KeyZ) => {
                        let _ = self.engine.undo(0.04);
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::KeyY) => {
                        let _ = self.engine.redo(0.04);
                        self.sync_gpu_mesh();
                    }
                    PhysicalKey::Code(KeyCode::KeyS) => {
                        if let Some(step) = self.engine.export_primary_step("TactileCAD_Part") {
                            let _ = std::fs::write("TactileCAD_Part.step", &step);
                            eprintln!("Exported TactileCAD_Part.step ({} bytes)", step.len());
                        }
                    }
                    _ => {}
                }
            }
            WindowEvent::RedrawRequested => {
                if let Some(gpu) = &self.gpu {
                    if let Ok(frame) = gpu.surface.get_current_texture() {
                        let view = frame.texture.create_view(&wgpu::TextureViewDescriptor::default());
                        gpu.renderer.render(
                            &gpu.device,
                            &gpu.queue,
                            &view,
                            &self.camera,
                            self.selected_pick_id,
                        );
                        frame.present();
                    }
                }
            }
            _ => {}
        }
    }
}

fn main() {
    let event_loop = EventLoop::new().expect("create event loop");
    event_loop.set_control_flow(ControlFlow::Wait);
    let mut app = TactileCadApp::new();
    let _ = event_loop.run_app(&mut app);
}
