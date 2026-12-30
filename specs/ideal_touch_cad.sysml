package IdealTouchCAD {
    private import ScalarValues::*;

    /* =========================================================================
     * 1. DOMAIN TYPES & DESIGN TOKENS
     * ========================================================================= */
    enum def InputModality {
        enum Finger;
        enum ActiveStylus;
        enum StylusHover;
        enum Palm;
    }

    enum def LayoutProfile {
        enum PhonePortrait;     // aspect < 0.75, minDim < 450 dp
        enum PhoneLandscape;    // aspect > 1.50, minDim < 450 dp
        enum TabletCompact;     // split-screen or 7"-9"
        enum TabletExpanded;    // >= 10" full-screen
    }

    enum def TopologyKind {
        enum None;
        enum Vertex;
        enum Edge;
        enum SketchProfile;
        enum Face;
        enum SolidBody;
        enum DatumPlane;
    }

    attribute def TouchSample {
        attribute x_dp : Real;
        attribute y_dp : Real;
        attribute pressure : Real;        // [0.0 .. 1.0]
        attribute tilt_deg : Real;        // [0.0 .. 90.0]
        attribute majorRadius_mm : Real;
        attribute modality : InputModality;
        attribute timestamp_ms : Real;
    }

    attribute def SelectionSignature {
        attribute count : Integer;
        attribute primaryKind : TopologyKind;
        attribute secondaryKind : TopologyKind;
        attribute isCoplanar : Boolean;
        attribute isConcentric : Boolean;
    }

    /* =========================================================================
     * 2. SYSTEM REQUIREMENTS & QUANTITATIVE CONSTRAINTS
     * ========================================================================= */
    requirement def TouchErgonomicsReq {
        doc /* Input disambiguation, hit-testing, and occlusion avoidance. */
        attribute fingerPickRadius_dp : Real;
        attribute stylusPickRadius_dp : Real;
        attribute minTouchTarget_mm : Real;
        attribute loupeVerticalOffset_mm : Real;
        attribute palmFalsePositiveRate : Real;

        require constraint {
            fingerPickRadius_dp >= 18.0 and fingerPickRadius_dp <= 24.0 and
            stylusPickRadius_dp >= 6.0 and stylusPickRadius_dp <= 10.0 and
            minTouchTarget_mm >= 9.0 and
            loupeVerticalOffset_mm >= 22.0 and
            palmFalsePositiveRate <= 0.001
        }
    }

    requirement def SmallScreenAdaptivityReq {
        doc /* Viewport supremacy across aspect ratios from 4:3 (1.33) to 21:9 (2.33). */
        attribute supportedMinAspect : Real;
        attribute supportedMaxAspect : Real;
        attribute unobstructedCanvasRatio : Real;
        attribute autoHideChromeOnOrbit : Boolean;
        attribute usesCustomCadNumpad : Boolean;

        require constraint {
            supportedMinAspect <= 0.42 and   // 9:21 portrait
            supportedMaxAspect >= 2.38 and   // 21:9 landscape
            unobstructedCanvasRatio >= 0.85 and
            autoHideChromeOnOrbit == true and
            usesCustomCadNumpad == true
        }
    }

    requirement def RealTimeResponsivenessReq {
        doc /* Frame pacing, stylus ink-to-photon, and live B-Rep preview budgets. */
        attribute targetRefreshRate_Hz : Real;
        attribute stylusInkToPhoton_ms : Real;
        attribute hitTestLatency_ms : Real;
        attribute livePreviewSolve_ms : Real;

        require constraint {
            targetRefreshRate_Hz >= 120.0 and
            stylusInkToPhoton_ms <= 16.0 and
            hitTestLatency_ms <= 8.0 and
            livePreviewSolve_ms <= 50.0
        }
    }

    requirement def CognitiveAndVisualQualityReq {
        doc /* Context pruning, WCAG readability, and spatial legibility. */
        attribute maxVisibleContextualTools : Integer;
        attribute hudContrastRatio : Real;
        attribute tabularNumericGlyphs : Boolean;
        attribute pbrWithAoAndAnalyticalEdges : Boolean;

        require constraint {
            maxVisibleContextualTools <= 7 and
            hudContrastRatio >= 4.5 and
            tabularNumericGlyphs == true and
            pbrWithAoAndAnalyticalEdges == true
        }
    }

    requirement def GeometricFidelityReq {
        doc /* Exact manifold B-Rep core with lossless industrial interoperability. */
        attribute usesExactBRep : Boolean;
        attribute linearTolerance_mm : Real;
        attribute supportsStepAp242 : Boolean;
        attribute supportsDirectAndParametric : Boolean;

        require constraint {
            usesExactBRep == true and
            linearTolerance_mm <= 0.0001 and
            supportsStepAp242 == true and
            supportsDirectAndParametric == true
        }
    }

    /* =========================================================================
     * 3. INTERFACE PORTS
     * ========================================================================= */
    port def RawInputPort {
        out item touchStream : TouchSample;
    }

    port def SemanticIntentPort {
        out item cameraDelta_mat4 : Real;
        out item pickRay_ndc : Real;
        out item strokePoints_2d : Real;
        out item manipulatorDrag_mm : Real;
        out item undoRedoTrigger : Integer;
    }

    port def ContextHudPort {
        in item selection : SelectionSignature;
        in item activeProfile : LayoutProfile;
        out item commandId : String;
        out item numericExpression : String;
    }

    port def GeometryQueryPort {
        in item opRequest : String;
        out item tessellatedMeshHandle : Integer;
        out item analyticalEdgeBufferHandle : Integer;
        out item pickResult : SelectionSignature;
    }

    port def RenderCommandPort {
        in item meshHandle : Integer;
        in item edgeHandle : Integer;
        in item gizmoOverlay : String;
        in item loupeActive : Boolean;
    }

    /* =========================================================================
     * 4. LOGICAL SYSTEM ARCHITECTURE
     * ========================================================================= */
    part def InputDisambiguationEngine {
        doc /* Separates palm, finger navigation, stylus hover, and stroke intent. */
        port rawIn : ~RawInputPort;
        port intentOut : SemanticIntentPort;

        part palmRejector;
        part bimanualGestureClassifier;
        part strokeRegularizer {
            doc /* Online RDP simplification + least-squares Line/Arc/Circle/Spline fitter. */
        }
        part hapticFeedbackDriver {
            doc /* Fires 5-10ms LRA ticks on grid/angle/constraint snaps. */
        }
    }

    part def AdaptiveHudLayoutEngine {
        doc /* Computes safe-area insets, thumb-arc geometry, and context-filtered actions. */
        port hudPort : ContextHudPort;

        attribute currentProfile : LayoutProfile;
        attribute canvasCoverageRatio : Real;

        part breakpointResolver;
        part contextActionFilter {
            doc /* Maps SelectionSignature -> <= 7 valid commands (Noun-Verb inversion). */
        }
        part floatingGizmoProjector {
            doc /* Projects 3D drag arrows & tabular-numeral dimension pills to 2D HUD. */
        }
        part bottomSheetDrawer {
            doc /* Collapsible parametric history & properties with 0%/28%/60% detents. */
        }
        part cadExpressionNumpad {
            doc /* Floating expression keypad + rotary scrub dial; bypasses OS keyboard. */
        }
    }

    part def HybridGeometryCore {
        doc /* Deterministic exact B-Rep kernel bridged with a lazy parametric DAG. */
        port geomPort : GeometryQueryPort;

        part brepKernel {
            doc /* Manifold solid modeling, booleans, fillets/chamfers, exact NURBS. */
        }
        part sketchConstraintSolver {
            doc /* 2D/3D DogLeg/Levenberg-Marquardt solver with DOF color diagnostics. */
        }
        part dualModeFeatureGraph {
            doc /* Records direct push/pull deltas as replayable parametric nodes. */
        }
        part asyncTessellationWorker {
            doc /* Background LOD mesher + analytical silhouette/crease extractor. */
        }
    }

    part def ViewportRenderEngine {
        doc /* 120Hz Metal/Vulkan/WebGPU renderer focused on spatial legibility. */
        port renderIn : RenderCommandPort;

        part pbrStudioPipeline {
            doc /* Soft studio IBL matcaps + neutral low-chroma materials. */
        }
        part gtaoPass {
            doc /* Ground-Truth Ambient Occlusion for crisp crease/cavity depth cues. */
        }
        part analyticalEdgePass {
            doc /* Anti-aliased topological edge & hidden-line rendering. */
        }
        part gpuPickIdBuffer {
            doc /* Hierarchical Vertex > Edge > Face screen-space pick buffer (<8ms). */
        }
        part cameraSpringController {
            doc /* Quaternion-slerp spring-damped transitions for plane alignment. */
        }
    }

    part def PersistenceAndInterop {
        doc /* Local-first versioned storage and lossless CAD exchange. */
        part opLogStore {
            doc /* Append-only parametric op-log enabling instant undo/redo & branching. */
        }
        part stepAp242Translator;
        part mesh3mfStlTranslator;
        part vectorDxfSvgTranslator;
    }

    /* =========================================================================
     * 5. INTERACTION STATE MACHINE (CORE UX GRAMMAR)
     * ========================================================================= */
    state def CadInteractionFSM {
        entry; then IdleNavigate;

        state IdleNavigate {
            doc /* >=90% viewport open. Finger drags orbit; pinch zooms. */
        }

        state LoupePrecisionPick {
            doc /* Finger long-press (>250ms) opens 2.5x offset reticle (+25mm Y). */
        }

        state EntitySelected {
            doc /* Context pill shows <=7 valid ops; 3D direct-drag gizmos appear. */
        }

        state DirectManipulate {
            doc /* Dragging gizmo live-solves B-Rep ghost preview + snaps + haptics. */
        }

        state SketchActive {
            doc /* Camera slerps normal to plane; stylus draws regularized curves;
                 * non-dominant hand remains free to pan/zoom canvas. */
        }

        state NumericEditOverlay {
            doc /* Tapping a floating dimension pill opens compact CAD numpad/dial. */
        }

        transition t_tapSelect
            first IdleNavigate
            accept tapHit
            then EntitySelected;

        transition t_longPressLoupe
            first IdleNavigate
            accept fingerLongPress
            then LoupePrecisionPick;

        transition t_loupeCommit
            first LoupePrecisionPick
            accept fingerLift
            then EntitySelected;

        transition t_dragGizmo
            first EntitySelected
            accept gizmoDragStart
            then DirectManipulate;

        transition t_commitManipulate
            first DirectManipulate
            accept pointerUp
            then EntitySelected;

        transition t_tapDimension
            first EntitySelected
            accept dimensionPillTap
            then NumericEditOverlay;

        transition t_commitDimension
            first NumericEditOverlay
            accept expressionConfirmed
            then EntitySelected;

        transition t_enterSketch
            first EntitySelected
            accept sketchOnFaceOrPlane
            then SketchActive;

        transition t_exitSketch
            first SketchActive
            accept sketchClosed
            then IdleNavigate;

        transition t_clearSelection
            first EntitySelected
            accept tapEmptyCanvas
            then IdleNavigate;
    }

    /* =========================================================================
     * 6. TOP-LEVEL SYSTEM ASSEMBLY & REQUIREMENT ALLOCATION
     * ========================================================================= */
    part def IdealTouchCadSystem {
        part inputEngine     : InputDisambiguationEngine;
        part hudEngine       : AdaptiveHudLayoutEngine;
        part geomCore        : HybridGeometryCore;
        part renderEngine    : ViewportRenderEngine;
        part storage         : PersistenceAndInterop;

        exhibit state uxController : CadInteractionFSM;

        /* Requirement Verification Allocations */
        requirement touchReq   : TouchErgonomicsReq;
        requirement screenReq  : SmallScreenAdaptivityReq;
        requirement perfReq    : RealTimeResponsivenessReq;
        requirement visualReq  : CognitiveAndVisualQualityReq;
        requirement geomReq    : GeometricFidelityReq;

        satisfy touchReq  by inputEngine;
        satisfy screenReq by hudEngine;
        satisfy perfReq   by renderEngine;
        satisfy visualReq by hudEngine;
        satisfy visualReq by renderEngine;
        satisfy geomReq   by geomCore;
        satisfy geomReq   by storage;
    }
}
