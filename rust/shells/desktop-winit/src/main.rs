#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::collections::HashMap;
use std::sync::{Arc, Condvar, Mutex};
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::Instant;

use cad_brep::{pack_pick_id, AnalyticRustKernel, OriginTag, ThroughHoleSpec, TopoKey, TopoKind};
use cad_doc::pmi::{
    compute_iso286_fit_pair, validate_pmi_model, DatumFeature, DatumRef, FeatureControlFrame,
    GdtCharacteristic, MaterialModifier, PmiModel, ZoneShape,
};
use cad_doc::{CadOp, DocumentEngine, SceneSnapshot};
use cad_input::{filter_context_actions, CadEvent, CadInteractionFSM, SelectionSignature};
use cad_math::Vec2;
use cad_render::{CadRenderer, HudAction, OrbitCamera};
use cad_solver::{Constraint, Sketch2D};
use winit::application::ApplicationHandler;
use winit::event::{ElementState, MouseButton, MouseScrollDelta, TouchPhase, WindowEvent};
use winit::event_loop::{ActiveEventLoop, ControlFlow, EventLoop};
use winit::keyboard::{KeyCode, PhysicalKey};
use winit::window::{Window, WindowId};

enum WorkerCmd {
    PushOp(CadOp),
    Undo,
    Redo,
    ExportStep(String),
}

struct AsyncKernelWorker {
    pending: Arc<(Mutex<Option<(u64, WorkerCmd)>>, Condvar)>,
    latest_snap: Arc<Mutex<Arc<SceneSnapshot>>>,
    seq_issued: Arc<AtomicU64>,
    seq_done: Arc<AtomicU64>,
}

impl AsyncKernelWorker {
    fn spawn(mut engine: DocumentEngine<AnalyticRustKernel>) -> Self {
        let initial = engine.latest_snapshot();
        let pending = Arc::new((Mutex::new(None::<(u64, WorkerCmd)>), Condvar::new()));
        let latest_snap = Arc::new(Mutex::new(initial));
        let seq_issued = Arc::new(AtomicU64::new(0));
        let seq_done = Arc::new(AtomicU64::new(0));

        let p_bg = pending.clone();
        let s_bg = latest_snap.clone();
        let d_bg = seq_done.clone();
        std::thread::Builder::new()
            .name("tcad-brep-worker".into())
            .spawn(move || loop {
                let (lock, cvar) = &*p_bg;
                let item = {
                    let mut guard = lock.lock().unwrap();
                    while guard.is_none() {
                        guard = cvar.wait(guard).unwrap();
                    }
                    guard.take().unwrap()
                };
                let (seq, cmd) = item;
                match cmd {
                    WorkerCmd::PushOp(op) => {
                        let _ = engine.push_op(op, 0.006);
                    }
                    WorkerCmd::Undo => {
                        let _ = engine.undo(0.006);
                    }
                    WorkerCmd::Redo => {
                        let _ = engine.redo(0.006);
                    }
                    WorkerCmd::ExportStep(name) => {
                        if let Some(step) = engine.export_primary_step(&name) {
                            let path = format!("{name}.step");
                            let _ = std::fs::write(&path, &step);
                            eprintln!("Exported {path} ({} bytes)", step.len());
                        }
                    }
                }
                if let Ok(mut slot) = s_bg.lock() {
                    *slot = engine.latest_snapshot();
                }
                d_bg.store(seq, Ordering::Release);
            })
            .expect("spawn brep worker");

        Self { pending, latest_snap, seq_issued, seq_done }
    }

    /// Latest-wins non-blocking submission: drops stale queued ops when dragging fast.
    fn submit(&self, cmd: WorkerCmd) {
        let seq = self.seq_issued.fetch_add(1, Ordering::AcqRel) + 1;
        let (lock, cvar) = &*self.pending;
        if let Ok(mut guard) = lock.lock() {
            *guard = Some((seq, cmd));
            cvar.notify_one();
        }
    }

    fn poll_snapshot(&self, uploaded_seq: &mut u64) -> Option<Arc<SceneSnapshot>> {
        let done = self.seq_done.load(Ordering::Acquire);
        if done > *uploaded_seq {
            if let Ok(guard) = self.latest_snap.try_lock() {
                *uploaded_seq = done;
                return Some(guard.clone());
            }
        }
        None
    }

    fn current_snapshot(&self) -> Arc<SceneSnapshot> {
        self.latest_snap.lock().unwrap().clone()
    }
}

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
    worker: AsyncKernelWorker,
    uploaded_seq: u64,
    camera: OrbitCamera,
    fsm: CadInteractionFSM,
    selected_pick_id: u32,
    fillet_r: f64,
    as_chamfer: bool,
    unit_inches: bool,
    section_on: bool,
    pmi_summary: String,
    dragging: bool,
    drag_moved: bool,
    last_cursor: Option<(f64, f64)>,
    cursor_px: (f64, f64),
    touches: HashMap<u64, (f64, f64)>,
    touch_peak: usize,
    touch_moved: bool,
    touch_start: Option<Instant>,
    pinch_dist0: Option<f64>,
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
            0.006,
        );
        let _ = engine.push_op(CadOp::Extrude { feature_id: 1, sketch_id: 1, height_mm: 12.0 }, 0.006);
        let _ = engine.push_op(
            CadOp::FilletCorners {
                feature_id: 1,
                corner_radii: vec![(0, 5.0), (1, 5.0), (2, 5.0), (3, 5.0)],
                as_chamfer: false,
            },
            0.006,
        );
        let _ = engine.push_op(
            CadOp::AddThroughHole {
                feature_id: 1,
                hole: ThroughHoleSpec { id: 1, center: Vec2::new(25.0, 15.0), radius: 5.0 },
            },
            0.006,
        );

        let pmi = PmiModel {
            datums: vec![
                DatumFeature { id: 1, label: "A".into(), host_face_tag: "CapBottom".into(), is_feature_of_size: false, anchor_normal: [0.0, 0.0, -1.0] },
                DatumFeature { id: 2, label: "B".into(), host_face_tag: "SidePlane:0".into(), is_feature_of_size: false, anchor_normal: [0.0, -1.0, 0.0] },
                DatumFeature { id: 3, label: "C".into(), host_face_tag: "SidePlane:3".into(), is_feature_of_size: false, anchor_normal: [-1.0, 0.0, 0.0] },
            ],
            fcfs: vec![FeatureControlFrame {
                id: 1, name: "BorePos".into(), characteristic: GdtCharacteristic::Position,
                zone_shape: ZoneShape::Diameter, tolerance_mm: 0.15, mat_mod: MaterialModifier::Mmc,
                datums: vec![
                    DatumRef { label: "A".into(), boundary_mod: MaterialModifier::Rfs },
                    DatumRef { label: "B".into(), boundary_mod: MaterialModifier::Rfs },
                    DatumRef { label: "C".into(), boundary_mod: MaterialModifier::Rfs },
                ],
                has_lower_segment: false, lower_tolerance_mm: 0.0, lower_datums: vec![],
                is_feature_of_size: true, is_internal_fos: true, nominal_size_mm: 10.0, tol_plus_mm: 0.015, tol_minus_mm: 0.0,
                host_face_tag: "Hole:1".into(),
            }],
        };
        let pmi_errs = validate_pmi_model(&pmi);
        let fit = compute_iso286_fit_pair(8.0, "H7", "g6");
        let pmi_summary = format!(
            "PMI:{}D/{}FCF({}){}",
            pmi.datums.len(),
            pmi.fcfs.len(),
            if pmi_errs.is_empty() { "OK" } else { "WARN" },
            fit.map(|f| format!(" H7/g6:[{:+.0},{:+.0}]um", f.min_clearance_mm * 1000.0, f.max_clearance_mm * 1000.0)).unwrap_or_default()
        );

        Self {
            gpu: None,
            worker: AsyncKernelWorker::spawn(engine),
            uploaded_seq: 0,
            camera: OrbitCamera::default(),
            fsm: CadInteractionFSM::default(),
            selected_pick_id: 0,
            fillet_r: 5.0,
            as_chamfer: false,
            unit_inches: false,
            section_on: false,
            pmi_summary,
            dragging: false,
            drag_moved: false,
            last_cursor: None,
            cursor_px: (0.0, 0.0),
            touches: HashMap::new(),
            touch_peak: 0,
            touch_moved: false,
            touch_start: None,
            pinch_dist0: None,
        }
    }

    fn execute_hud_action(&mut self, action: HudAction) {
        let top_key = TopoKey { feature_id: 1, kind: TopoKind::Face, origin: OriginTag::CapTop };
        match action {
            HudAction::PushPlus => {
                self.worker.submit(WorkerCmd::PushOp(CadOp::DirectPushFace { target_face: top_key, delta_height_mm: 2.0 }));
            }
            HudAction::PushMinus => {
                self.worker.submit(WorkerCmd::PushOp(CadOp::DirectPushFace { target_face: top_key, delta_height_mm: -2.0 }));
            }
            HudAction::ToggleChamfer => {
                self.as_chamfer = !self.as_chamfer;
                let r = self.fillet_r;
                let ch = self.as_chamfer;
                self.worker.submit(WorkerCmd::PushOp(CadOp::FilletCorners {
                    feature_id: 1,
                    corner_radii: vec![(0, r), (1, r), (2, r), (3, r)],
                    as_chamfer: ch,
                }));
            }
            HudAction::Undo => self.worker.submit(WorkerCmd::Undo),
            HudAction::Redo => self.worker.submit(WorkerCmd::Redo),
            HudAction::ExportStep => self.worker.submit(WorkerCmd::ExportStep("TactileCAD_Part".into())),
            HudAction::ResetView => {
                self.camera = OrbitCamera::default();
            }
        }
        if let Some(gpu) = &self.gpu {
            gpu.window.request_redraw();
        }
    }

    fn refresh_title(&self) {
        if let Some(gpu) = &self.gpu {
            let mode = if self.as_chamfer { "Chamfer" } else { "Fillet" };
            let r_str = if self.unit_inches {
                format!("{:.3}in", self.fillet_r / 25.4)
            } else {
                format!("{:.1}mm", self.fillet_r)
            };
            let sec = if self.section_on { " | Section:ON" } else { "" };
            gpu.window.set_title(&format!(
                "TactileCAD wgpu 4xMSAA | {mode} R={r_str}{sec} | {} | [U]Units [X]Sec [C]Chamfer [S]STEP",
                self.pmi_summary
            ));
        }
    }

    fn sync_pending_snapshot(&mut self) {
        if let Some(snap) = self.worker.poll_snapshot(&mut self.uploaded_seq) {
            if let Some(gpu) = &mut self.gpu {
                gpu.renderer.upload_meshes(&gpu.device, &snap.meshes);
                gpu.window.request_redraw();
            }
            self.refresh_title();
        }
    }
}

impl ApplicationHandler for TactileCadApp {
    fn resumed(&mut self, event_loop: &ActiveEventLoop) {
        if self.gpu.is_some() {
            return;
        }
        let attrs = Window::default_attributes()
            .with_title("TactileCAD (wgpu Async) - Click Bottom HUD Capsules | Drag: Orbit | Tap/RightClick: GPU Pick");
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
        renderer.upload_meshes(&device, &self.worker.current_snapshot().meshes);

        self.gpu = Some(GpuState { window, surface, device, queue, config, renderer });
    }

    fn about_to_wait(&mut self, _event_loop: &ActiveEventLoop) {
        self.sync_pending_snapshot();
    }

    fn window_event(&mut self, event_loop: &ActiveEventLoop, _id: WindowId, event: WindowEvent) {
        self.sync_pending_snapshot();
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
                        if (position.x - lx).hypot(position.y - ly) > 2.0 {
                            self.drag_moved = true;
                        }
                        self.camera.orbit(position.x - lx, position.y - ly);
                        if let Some(gpu) = &self.gpu {
                            gpu.window.request_redraw();
                        }
                    }
                    self.last_cursor = Some(self.cursor_px);
                }
            }
            WindowEvent::MouseInput { state, button: MouseButton::Left, .. } => match state {
                ElementState::Pressed => {
                    self.dragging = true;
                    self.drag_moved = false;
                    self.last_cursor = Some(self.cursor_px);
                }
                ElementState::Released => {
                    let was_click = !self.drag_moved;
                    self.dragging = false;
                    self.last_cursor = None;
                    if was_click {
                        let hud_act = self.gpu.as_ref().and_then(|gpu| {
                            CadRenderer::hit_test_hud_capsule(
                                self.cursor_px.0 as f32,
                                self.cursor_px.1 as f32,
                                gpu.config.width,
                                gpu.config.height,
                                self.selected_pick_id,
                            )
                        });
                        if let Some(act) = hud_act {
                            self.execute_hud_action(act);
                        } else if let Some(gpu) = &self.gpu {
                            let hit = gpu.renderer.pick_at(
                                &gpu.device,
                                &gpu.queue,
                                &self.camera,
                                self.cursor_px.0.max(0.0) as u32,
                                self.cursor_px.1.max(0.0) as u32,
                                10,
                            );
                            self.selected_pick_id = hit.map(|(k, id)| pack_pick_id(k, id)).unwrap_or(0);
                            let _ = self.fsm.dispatch(if hit.is_some() { CadEvent::TapHit } else { CadEvent::TapEmptyCanvas });
                            gpu.window.request_redraw();
                        }
                    }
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
                    }
                    gpu.window.request_redraw();
                }
            }
            WindowEvent::Touch(t) => {
                let pos = (t.location.x, t.location.y);
                match t.phase {
                    TouchPhase::Started => {
                        if self.touches.is_empty() {
                            self.touch_peak = 0;
                            self.touch_moved = false;
                            self.touch_start = Some(Instant::now());
                        }
                        self.touches.insert(t.id, pos);
                        self.touch_peak = self.touch_peak.max(self.touches.len());
                        if self.touches.len() == 2 {
                            let pts: Vec<(f64, f64)> = self.touches.values().copied().collect();
                            self.pinch_dist0 = Some((pts[0].0 - pts[1].0).hypot(pts[0].1 - pts[1].1));
                        }
                    }
                    TouchPhase::Moved => {
                        if let Some(prev) = self.touches.insert(t.id, pos) {
                            let dx = pos.0 - prev.0;
                            let dy = pos.1 - prev.1;
                            if dx.hypot(dy) > 3.0 { self.touch_moved = true; }
                            if self.touches.len() == 1 {
                                self.camera.orbit(dx, dy);
                                if let Some(gpu) = &self.gpu { gpu.window.request_redraw(); }
                            } else if self.touches.len() == 2 {
                                let pts: Vec<(f64, f64)> = self.touches.values().copied().collect();
                                let d = (pts[0].0 - pts[1].0).hypot(pts[0].1 - pts[1].1);
                                if let Some(d0) = self.pinch_dist0 {
                                    if d0 > 10.0 && d > 10.0 {
                                        self.camera.zoom(d0 / d);
                                        if let Some(gpu) = &self.gpu { gpu.window.request_redraw(); }
                                    }
                                }
                                self.pinch_dist0 = Some(d);
                            }
                        }
                    }
                    TouchPhase::Ended | TouchPhase::Cancelled => {
                        self.touches.remove(&t.id);
                        if self.touches.len() < 2 { self.pinch_dist0 = None; }
                        if self.touches.is_empty() {
                            let quick = self.touch_start.map(|s| s.elapsed().as_millis() < 320).unwrap_or(false);
                            if !self.touch_moved && quick {
                                if self.touch_peak == 2 {
                                    self.execute_hud_action(HudAction::Undo);
                                } else if self.touch_peak == 3 {
                                    self.execute_hud_action(HudAction::Redo);
                                } else if self.touch_peak == 1 {
                                    let hud_act = self.gpu.as_ref().and_then(|gpu| {
                                        CadRenderer::hit_test_hud_capsule(
                                            pos.0 as f32, pos.1 as f32,
                                            gpu.config.width, gpu.config.height, self.selected_pick_id,
                                        )
                                    });
                                    if let Some(act) = hud_act {
                                        self.execute_hud_action(act);
                                    } else if let Some(gpu) = &self.gpu {
                                        let hit = gpu.renderer.pick_at(
                                            &gpu.device, &gpu.queue, &self.camera,
                                            pos.0.max(0.0) as u32, pos.1.max(0.0) as u32, 18,
                                        );
                                        self.selected_pick_id = hit.map(|(k, id)| pack_pick_id(k, id)).unwrap_or(0);
                                        let _ = self.fsm.dispatch(if hit.is_some() { CadEvent::TapHit } else { CadEvent::TapEmptyCanvas });
                                        gpu.window.request_redraw();
                                    }
                                }
                            }
                            self.touch_peak = 0;
                        }
                    }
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
                match event.physical_key {
                    PhysicalKey::Code(KeyCode::ArrowUp) => self.execute_hud_action(HudAction::PushPlus),
                    PhysicalKey::Code(KeyCode::ArrowDown) => self.execute_hud_action(HudAction::PushMinus),
                    PhysicalKey::Code(KeyCode::KeyF) => {
                        self.fillet_r = (self.fillet_r + 1.0).min(12.0);
                        let r = self.fillet_r;
                        self.worker.submit(WorkerCmd::PushOp(CadOp::FilletCorners {
                            feature_id: 1,
                            corner_radii: vec![(0, r), (1, r), (2, r), (3, r)],
                            as_chamfer: self.as_chamfer,
                        }));
                    }
                    PhysicalKey::Code(KeyCode::KeyG) => {
                        self.fillet_r = (self.fillet_r - 1.0).max(0.0);
                        let r = self.fillet_r;
                        self.worker.submit(WorkerCmd::PushOp(CadOp::FilletCorners {
                            feature_id: 1,
                            corner_radii: vec![(0, r), (1, r), (2, r), (3, r)],
                            as_chamfer: self.as_chamfer,
                        }));
                    }
                    PhysicalKey::Code(KeyCode::KeyC) => self.execute_hud_action(HudAction::ToggleChamfer),
                    PhysicalKey::Code(KeyCode::KeyU) => {
                        self.unit_inches = !self.unit_inches;
                        self.refresh_title();
                    }
                    PhysicalKey::Code(KeyCode::KeyX) => {
                        self.section_on = !self.section_on;
                        self.refresh_title();
                        if let Some(gpu) = &self.gpu { gpu.window.request_redraw(); }
                    }
                    PhysicalKey::Code(KeyCode::KeyZ) => self.execute_hud_action(HudAction::Undo),
                    PhysicalKey::Code(KeyCode::KeyY) => self.execute_hud_action(HudAction::Redo),
                    PhysicalKey::Code(KeyCode::KeyS) => self.execute_hud_action(HudAction::ExportStep),
                    _ => {}
                }
            }
            WindowEvent::RedrawRequested => {
                self.sync_pending_snapshot();
                if let Some(gpu) = &self.gpu {
                    if let Ok(frame) = gpu.surface.get_current_texture() {
                        let view = frame.texture.create_view(&wgpu::TextureViewDescriptor::default());
                        let clip = if self.section_on { [0.0, 0.0, 1.0, -7.5] } else { [0.0, 0.0, 0.0, 1.0] };
                        gpu.renderer.render_with_clip(
                            &gpu.device,
                            &gpu.queue,
                            &view,
                            &self.camera,
                            self.selected_pick_id,
                            clip,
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
