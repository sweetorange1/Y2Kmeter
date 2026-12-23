# Y2Kmeter Full Test Specification & QA Verification Standard (v3.7.4+)

> **Authoritative QA & Performance Gate Specification for `Y2Kmeter`**
> Covers end-to-end functional & state persistence invariants, deterministic visual parity & dual-path (`OpenGL` vs `CPU`) verification, live dual-`OpenGLContext` (`Y2KM_TEST_MODE=0`) UI-responsiveness watchdog & Steam-Overlay swapchain-free `IDCompositionSurface` parity verification, `22 Modules x 6 Skins = 132` orthogonal Toybox click-effect & hold-read decoupling verification, Release+LTO performance/pacing/leak SLAs, complete inventory of all 41 C++ test/benchmark targets in `tests/`, and adversarial abnormal/extreme edge-case torture tests.

---

## 1. Test Architecture & Hermetic Safety Invariants

### 1.1 Five-Tier Verification Pyramid

| Tier | Suite Class | Build / Runtime | Wall-Clock Budget | Gate Role |
|---|---|---|---|---|
| **Tier 0** | Pure C++17 Zero-JUCE Unit Suites | Release / ASan, zero JUCE link | `< 2.0 s` | DSP math, FFT, pitch/tempo/spectrogram engines, `VBlankPacer`, `DegradationController`, `PaletteGenerator`, `ToyPhysics`, `WindowsFullScreenGuard`, `WinStickDesktopIcons` |
| **Tier 1** | Hermetic Headless JUCE Functional & Persistence Suites | Release (`Y2KM_TEST_MODE=1`, `Y2KM_DISABLE_OS_AUTOSTART=1`) | `< 50.0 s` (`ctest -j 4`) | All 30 `ModuleType` ordinals (22 active + 8 retired), 100 built-in presets, shortcodes, Workshop, Winamp/WMP, MP4 exporter, Share Card, Wallpaper/Tray/Stick, VST3 DAW isolation, 8-language i18n |
| **Tier 2** | Deterministic Visual Parity & Dual-Path (GL vs CPU) Gate | Release offscreen `SoftwareImageType` + cloaked WGL 4.6 FBO | `< 20.0 s` | Pixel SHA-256 / max-byte-diff / RMSE parity across 6 Skins x 13 Themes x 4 Backdrops, `GlDirectRenderer` FBO vs `paintLegacyContent` alignment, Liang-Barsky self-clip zero-bleed check |
| **Tier 3** | Performance, Frame-Pacing & Resource-Leak SLA Gate | Release + LTO (`/O2 /Ob3 /GL /LTCG`) on 4K @ 150% DPI (`3840x2088`) | `< 35.0 s` | `Y2Kmeter_perf_audit_bench` (234-combo sweep + all-module microbenches) + `Y2Kmeter_toybox_bench` (WGL `GL_TIME_ELAPSED` + QPC) + resource/handle/refcount soak |
| **Tier 4** | Adversarial, Extreme Edge-Case & Live-GL Watchdog Suites | `Y2Kmeter_extreme_torture_test` + `Y2Kmeter_live_gl_winamp_watchdog_test` | `< 38.0 s` | Pathological audio (`NaN`/`Inf`/denormals/DC/spikes/`8k..384kHz`/`0..65536` blocks/`0..8` ch), `1x1..8K` resize & live dual-`OpenGLContext` (`Y2KM_TEST_MODE=0`) Winamp/all-module UI-responsiveness `DbgHelp` `StackWalk64` watchdog, malformed XML/shortcodes/zip-bombs/corrupt `.wsz`/`.wmz`, loopback HTTP tarpits |

### 1.2 Mandatory Hermetic Safety Rules (Every Automated Test Binary)

1. **Zero User Profile Mutation**: Every JUCE test `main()` must set `Y2KM_TEST_MODE=1` and `Y2KM_DISABLE_OS_AUTOSTART=1` **before** constructing `juce::ScopedJuceInitialiser_GUI`, isolating settings, theme library, Workshop cache, and telemetry files inside `%TEMP%` subdirectories cleaned up on exit.
2. **Zero Desktop / Focus Hijack**: Never spawn visible uncloaked OS windows or steal foreground focus in `ctest`. Any Win32 native peer required for real WGL / `juce::OpenGLContext` testing must immediately enable `DWMWA_CLOAK` (`attribute 13`) before/upon `setVisible(true)`.
3. **Strict `SoftwareImageType{}` Offscreen Buffers**: All CPU offscreen renders and golden PNG captures must explicitly construct `juce::Image (..., juce::SoftwareImageType {})` — never `OpenGLImageType` and never default platform image types (prevents implicit Direct2D/COM spin-up and cross-GL-context dangling pointers).
4. **Static State Restoration**: Tests mutating `PinkXP` (theme, skin, backdrop, `BackdropVisibility`, `PresetDecor`, `uiScale`), `ThemeLibrary`, `y2k::i18n`, `UtilityModule::quickSwitchBar`, `y2k::workshop_web`, or `y2k::steam` mock backends must wrap execution in RAII restoration guards.

---

## 2. Complete Inventory of `tests/` Targets (36 Registered CTest Suites + 3 Benchmark/Diag Targets)

### 2.1 Registered CTest Suites (36 Targets)

| # | Source File | CMake Target | JUCE | Primary Subsystem Coverage | Visual Dump Hook |
|---|---|---|---|---|---|
| 01 | `tests/palette_test.cpp` | `Y2Kmeter_palette_test` | No | 360-deg OKLCH sweep, Q1-Q8 WCAG guardrails, 12 preset SSOT, `Y2KT1..4` share codes | `--overview`, `--golden` |
| 02 | `tests/toy_physics_test.cpp` | `Y2Kmeter_toy_test` | No | Spring convergence, damping, one-way platform hit, 2-bounce cap, dirty-rect union | None |
| 03 | `tests/music_analysis_test.cpp` | `Y2Kmeter_music_test` | No | `TempoEstimator` & `KeyEstimator`: multi-SR click tracks, silence, tempo/key modulations, 4-min bounded window | None |
| 04 | `tests/harmonic_pitch_test.cpp` | `Y2Kmeter_harmonic_pitch_test` | No | `HarmonicPitchEngine`: piano/808 WAVs, polyphonic chords, harmonic rejection | None |
| 05 | `tests/multires_spectrogram_test.cpp` | `Y2Kmeter_multires_spectrogram_test` | No | `MultiResSpectrogramEngine`: low+high coexistence, vibrato, crossover continuity, time-center alignment | None |
| 06 | `tests/param_system_test.cpp` | `Y2Kmeter_param_test` | No | `FreqScale` (`log`/`mel`/`linear` bijection & monotonicity) + `BandSplitter` LR4 3-band isolation | None |
| 07 | `tests/perf_pacing_test.cpp` | `Y2Kmeter_perf_pacing_test` | No | `VBlankPacer` (32/59.95/60/144/240Hz), `DegradationController`, `EmojiAtlasLayout`, `ModuleZOrder`, `OscilloscopeGeom/Sync`, `PerlerBeadRaster` | None |
| 08 | `tests/win_fullscreen_guard_test.cpp` | `Y2Kmeter_win_fullscreen_guard_test` | No | Windows FSO avoidance (1px trim on auto-hide taskbar), `HideRevealState`, `PureMeterHoverHint`, transparent gap pass-through | None |
| 09 | `tests/stick_desktop_icon_test.cpp` | `Y2Kmeter_stick_desktop_icon_test` | No | `WinStickDesktopIcons`: AppBar top/bottom/left/right squeeze, Explorer eviction simulation, crash journal recovery | None |
| 10 | `tests/background_state_test.cpp` | `Y2Kmeter_background_state_test` | Yes | `BackdropMode` non-persistence across `getStateInformation` while preserving `skinId`, `transparentOpacity`, layout | None |
| 11 | `tests/woven_scope_test.cpp` | `Y2Kmeter_woven_scope_test` | Yes | `WovenScopeModule` DSP history, Solid/Strand modes, GL snapshot & CPU fallback | `--render-preview <png>` |
| 12 | `tests/polar_radar_test.cpp` | `Y2Kmeter_polar_radar_test` | Yes | `VisualStageModule` (8 Polar Radar scenes), GL snapshot + overlay + CPU fallback | `--render-preview <dir>` |
| 13 | `tests/module_palette_test.cpp` | `Y2Kmeter_module_palette_test` | Yes | `ModulePalette`: `PaletteId` round-trip, dual-accent non-collapse, dark/light polarity, 13 modules' `ParamDef` migration | None |
| 14 | `tests/winamp_test.cpp` | `Y2Kmeter_winamp_test` | Yes | Winamp audio engine, `.wsz` & `.wmz` parsers, QuickJS runtime, 5-Tab Skin Museum, dock/shade/bridge, workspace QA | `--render-skins`, `--qa-visual-suite`, `--diag-*` |
| 15 | `tests/workshop_test.cpp` | `Y2Kmeter_workshop_test` | Yes | `Y2KPresetPackage` pack/unpack, privacy sanitization, sticker path allowlist, cross-res scaling, 16:9 preview card | `Y2K_DUMP_TOGGLE_PNG`, `Y2K_DUMP_MATRIX_PNG` |
| 16 | `tests/osc_harmonic_test.cpp` | `Y2Kmeter_osc_harmonic_test` | Yes | `OscilloscopeModule` hold 50x slow-mo & static freeze + `HarmonicRollModule` playable piano `PianoSineSynth` & Toybox | None |
| 17 | `tests/onboarding_test.cpp` | `Y2Kmeter_onboarding_test` | Yes | 5-second onboarding wizard, coachmark spotlight geometry avoidance, 6 skins x EN/ZH, UAF-safe self-close | `--dump-png`, `--dump-p04-screenshots` |
| 18 | `tests/telemetry_p01_test.cpp` | `Y2Kmeter_telemetry_p01_test` | Yes | UTC midnight gate, `pushStereo` active audio gate (`NaN`-safe), 10k jitter uniformity, 50x 10s-tarpit cancel `<500ms` | None |
| 19 | `tests/desktop_resident_p02_test.cpp` | `Y2Kmeter_desktop_resident_p02_test` | Yes | `PowerThrottleController` (Normal/15fps/0fps), fullscreen occluder whitelist, `WindowLayerMode`, Steam dual-track autostart | `--dump-p02-screenshots` |
| 20 | `tests/winamp_smtc_p03_test.cpp` | `Y2Kmeter_winamp_smtc_p03_test` | Yes | Retired `now_playing` XML skip, Winamp 4th magnetic ART deck, spinning vinyl, SMTC + ID3v2 APIC cover, privacy strip | `--dump-gm-winamp-3dir-shots` |
| 21 | `tests/track_card_p05_test.cpp` | `Y2Kmeter_track_card_p05_test` | Yes | `TrackCardModule`: multi-time-sig BAR formatting, 6 skins x 2 styles x 3 backdrops, inline edit (0 DAW Space theft), Base64 cover | `--dump-p05-screenshots`, `--dump-trackcard-gallery` |
| 22 | `tests/obs_overlay_p06_test.cpp` | `Y2Kmeter_obs_overlay_p06_test` | Yes | 3x 9:16 vertical recording frames, `ObsGuideContent` EN/ZH x 100%/150% DPI, `captureProtected` anti-freeze | `--export-vertical-presets`, `--dump-refinement-screenshots` |
| 23 | `tests/share_card_p09_test.cpp` | `Y2Kmeter_share_card_p09_test` | Yes | `ShareCardRenderer` (Current / 16:9 / 3:4), `ClipboardImage` `CF_DIB`, `Ctrl+Shift+S` focus guard | `--dump-p09-screenshots` |
| 24 | `tests/video_export_p08_test.cpp` | `Y2Kmeter_video_export_p08_test` | Yes | BT.709 NV12 (+/-1 LSB), rational Bresenham 0-drift stepping, real H.264+AAC MP4 via `IMFSourceReader`, `<500ms` cancel | `--dump-p08-*`, `--dump-r2-*` |
| 25 | `tests/R2BeforeAfterShotsTest.cpp` | `y2kmeter_tests` (`R2BeforeAfterShotsTest`) | Yes | 20 Round-2 UX regressions, 24-bit FLAC recorder state, 100 presets check, 6 overlay checkboxes, 19 Steam achievements, 8-lang dropdowns | `Y2KM_DUMP_BA_DIR`, `Y2KM_DUMP_P10_SHOT`, `Y2KM_DUMP_P11_LANG_DIR` |
| 26 | `tests/full_v37_p11_regression_test.cpp` | `Y2Kmeter_full_v37_p11_test` | Yes | Live HueRing drag across 6 skins (stack-overflow guard), 4 language dropdown color sync, 100 presets, Steam IPC storm guard | `Y2KM_DUMP_V37_AUDIT_DIR` |
| 27 | `tests/shortcode_workshop_test.cpp` | `Y2Kmeter_shortcode_workshop_test` | Yes | `Y2K-SET://` & `Y2K-WKS://` shortcodes, CJK comment extraction, CRC16, zip-bomb cap, clipboard banner & 1-click Undo | `Y2KM_DUMP_SHORTCODE_SHOTS` |
| 28 | `tests/pure_meter_hide_test.cpp` | `Y2Kmeter_pure_meter_hide_test` | Yes | Standalone & VST3 Pure-Meter Hide expansion, lock, right-click/Esc/corner-Show exit, exporter isolation, 7-lang packs | `--dump-screenshots` |
| 29 | `tests/comprehensive_qa_stress_test.cpp` | `Y2Kmeter_comprehensive_qa_test` | Yes | 100 presets sweep, Workshop teardown/rollback, all active modules drawer mid-drag delete, 2-instance VST3 lifecycle, VST3 DAW isolation | `--dump-dir` |
| 30 | `tests/window_resize_export_backdrop_test.cpp` | `Y2Kmeter_window_resize_export_backdrop_test` | Yes | Win32 8-way borderless resize, export uncovered backdrop rendering, bidirectional 2D seam-graph `ResponsiveLayoutSolver` | `--dump-shots` |
| 31 | `tests/module_edge_resize_test.cpp` | `Y2Kmeter_module_edge_resize_test` | Yes | Border resize hotzone isolation vs internal canvas drag/hold interactions across 11 interactive modules at 1.0x & 1.5x scale | None |
| 32 | `tests/milkdrop_follow_theme_test.cpp` | `Y2Kmeter_milkdrop_follow_theme_test` | Yes | `MilkdropTintPass::ThemeGrade` OKLCH math across 12+1 themes, UI sync, ValueTree/Package/ShortCode/APVTS persistence | None |
| 33 | `tests/milkdrop_auto_modes_test.cpp` | `Y2Kmeter_milkdrop_auto_modes_test` | Yes | `MilkdropAutoEngine` (`kTime`, `kBeat`, `kDrop`, `kKick`, `kSong`, silence pause, `NaN` guard), 2-row panel, APVTS & i18n | None |
| 34 | `tests/wallpaper_mode_test.cpp` | `Y2Kmeter_wallpaper_mode_test` | Yes | Win10/11 `WorkerW` vs Win11 24H2/25H2 sandwich classification, 1:1 stage, CLI/JumpList, 0px-drift detach round-trip | `--dump-screenshots` |
| 35 | `tests/extreme_adversarial_torture_test.cpp` | `Y2Kmeter_extreme_torture_test` | Yes | **Tier 2 + Tier 4 Unified Adversarial Suite**: Cloaked WGL `GlDirectRenderer` FBO vs CPU parity + 32px out-of-canvas scissor-bleed guard across 11 GL modules; `NaN`/`Inf`/denormal/DC/`1e6f`/`8k..384kHz`/`0..65536`-block/`0..8`-ch DSP torture; `1x1..8K` resize & live GL pop-out/dock storms; corrupt XML/shortcode/zip-bomb/BMP/`.wmz` QuickJS torture; Win32 GDI/USER/WorkingSet leak soak; loopback HTTP fault injection; 8-language `.lang` structural validator | None |
| 36 | `tests/live_gl_winamp_watchdog_test.cpp` | `Y2Kmeter_live_gl_winamp_watchdog_test` | Yes | **Live Desktop Dual-`OpenGLContext` (`Y2KM_TEST_MODE=0`) UI-Responsiveness Watchdog**: Cloaked real desktop `PluginEditor` + `FloatingModuleWindow` dual `OpenGLContext` rendering, 3-cycle live `WinampModule` add/autoPlay/SMTC/close, >320-texture `CachedImageList` rehash & cross-thread `ImagePixelData` eviction storm, all-module live GL sweep, and 4.5s `DbgHelp` `StackWalk64` deadlock detector (backups & restores `%APPDATA%\Y2Kmeter` settings byte-for-byte) | None |

### 2.2 Non-CTest Benchmark, Diagnostic & Utility Files (3 C++ Targets + 1 Script)

| # | File | CMake Target | Role |
|---|---|---|---|
| 37 | `tests/perf_audit_bench.cpp` | `Y2Kmeter_perf_audit_bench` | Headless JUCE 1.5x DPI (4K) performance benchmark: Perler bead raster, Large/Fullscreen `SystemMonitorModule` across 6 skins, `GlSafeComponentImageCache` `>2Mpx` auto-bypass, CRT `3840x2088` tiled scanlines & odd-Y phase parity, OKLCH/WCAG color math across 13 themes, `SkinCraft` caches, 234-combo sweep (`6 Skins x 13 Themes x 3 Backdrops`), v3.6.0 new-module suite, and `--gap04` / full per-module active + silent + CPU-fallback telemetry (`Spectrum`, `Spectrogram`, `Spectrogram3D`, `Oscilloscope`, `Phase`, `StereoField`, `StereoMap`, `TrackCard`, `VirtuPet`, `WmpSkinRuntime`) |
| 38 | `tests/toybox_bench.cpp` | `Y2Kmeter_toybox_bench` | Pure Win32 WGL 4.6 discrete-GPU (`NvOptimusEnablement=1`) offscreen `3840x2088` FBO micro-benchmark: GPU ToyBox batch pass (`0..400` emojis, QPC CPU + `GL_TIME_ELAPSED` GPU + pixel readback check), 9-module 4K GL Direct + 2x SSAA + `GlOpacityPass` across 6 skins, `ToyPhysics` step/pack, 25-module XML layout coalescing, Win32 D2D emoji prebake, 4-Oscilloscope Neon Cyber geometry & `OscilloscopeSync` |
| 39 | `tests/emoji_diag.cpp` | `Y2Kmeter_emoji_diag` | Local Win32 Direct2D / DirectWrite / WIC software color emoji (`Segoe UI Emoji`) diagnostic BMP dumper (+ `tests/gen_utf16.ps1` helper) |

---

## 3. End-to-End Functional & State Persistence Specification

### 3.1 Complete 30-Ordinal `ModuleType` Matrix

Every release and refactoring wave must verify **all 22 active modules** and **all 8 retired merged ordinals** (+ retired `now_playing` XML tag):

1. **Active `GlDirectModuleBase` Dual-Path Modules (11)**:
   `oscilloscope (2)`, `spectrum (3)`, `phase (4)`, `waveform (14)`, `spectrogram (16)`, `spectrogram3d (17)`, `stereoField (18)`, `stereoMap (19)`, `wovenScope (26)`, `harmonicRoll (27)`, `visualStage (28)`.
   - **Invariants**:
     - `buildGlSnapshot()`, `getGlCanvasBounds()`, `paintGlOverlay()`, and `paintLegacyContent()` must all succeed at arbitrary bounds (`16x16` up to `7680x4320`) without crash or GL error.
     - `AnalyserHub::Kind` reference counts (`Oscilloscope`, `Spectrum`, `Loudness`, `Phase`, `Dynamics`, `MusicAnalysis`) must increment on construction/enable and return to **exact `0`** after module destruction.
2. **Active Component-Painted / Dedicated-Context Modules (11)**:
   `loudness (1)`, `dynamics (5)`, `vuMeter (15)` (`VuNeedleRenderer.inl` 4 styles + `VuBarRenderer.inl` 5 styles), `virtuPet (20)` (always-floating desktop pet + `VirtuPetDex`), `milkdrop (21)` (libprojectM 4 dedicated GL context + 38 post-FX + Auto/Color/Wave/Tweak), `tempoKey (22)`, `recorder (23)` (WAV 32f + FLAC 24-bit), `systemMonitor (24)` (4 styles, 0-poll when hidden), `utility (25)` (7 sub-tools with independent `<tools>` persistence & absolute-timestamp stopwatch/timer), `winampPlayer (29)` (Standalone-only, `.wsz` + `.wmz` + 4-deck dock + 5-Tab Museum), `trackCard (30)` (Standalone SMTC + VST3 host playhead + Base64 cover).
3. **Retired Legacy Ordinals (8 + 1 XML tag)**:
   `lufsRealtime (6)`, `truePeak (7)`, `oscilloscopeWave (8)`, `phaseCorrelation (9)`, `phaseBalance (10)`, `dynamicsMeters (11)`, `dynamicsDr (12)`, `dynamicsCrest (13)`, plus `<MODULE type="now_playing"/>` (silently skipped without breaking sibling modules).
   - **Invariants**: Loading v2.x / v3.0 XML with retired type strings must resolve via `resolveRetiredModuleType()` into the surviving module with exact visual seed parameters, and missing newer `ParamDef.id` attributes must **never** overwrite seeded defaults.

### 3.2 Parameter & Persistence Contract (`ParamDef` Six-Way Invariant)

For every module with `setControlPanelEnabled(true)`:
1. **Idempotence**: `saveModuleSpecificState()` -> `restoreModuleSpecificState()` across every `ParamDef` (`choice`, `toggle`, `slider`, `text`) reproduces identical `getParamValue(id)` within `1e-5`.
2. **Boundary Clamping**: Calling `setParamValue(id, -1e9)` and `setParamValue(id, +1e9)` clamps cleanly to `[minVal, maxVal]` matching `restoreModuleSpecificState` `jlimit` bounds.
3. **Missing-Key Preservation**: Passing an empty `<state/>` `ValueTree` leaves current member defaults intact (`hasProperty` guard).
4. **Cache Invalidation**: Mutating any layout/color/scale parameter (`fftScale`, `direction`, `colorMap`, `meterType`, `needleDialStyle`, `barDialStyle`, `style`) invalidates static `SoftwareImageType` layers and updates `ModuleControlDrawer` controls on the very next frame.

### 3.3 Orthogonal Visual Matrix (`6 Skins x 13+ Themes x 4 Backdrops x 8 Languages x 4 DPI Scales`)

- **6 Skins**: `0:pinkXP`, `1:chrome`, `2:modern` (absorbs legacy `win11Fluent`), `3:glass`, `4:neon`, `5:crt`.
- **13 Theme Modes**: 12 built-in presets (`bubblegum` .. `blackPink`) + `custom` (`Y2KT1`..`Y2KT4` share codes) + `PresetDecor` (pattern/icon override without palette regeneration).
- **4 Backdrop Modes**: `normal`, `greenScreen` (`#00FF00` chroma canvas when unhovered), `transparent` (Windows DWM hardware alpha + `GlOpacityPass`), `transparentClickThrough` (`WS_EX_TRANSPARENT` + global recovery hotkey) x 6 `BackdropVisibility` element overrides.
- **8 Languages**: `en`, `zh-CN`, `zh-TW`, `ja-JP`, `ko-KR`, `ru-RU`, `es-ES`, `pt-BR` — 0 untranslated keys, 0 duplicate keys, 0 text clipping at `100%`, `125%`, `150%`, `200%` UI scale, and 4 language dropdowns (`Toolbar`, `OnboardingChooser`, `OnboardingCoach`, `ObsGuide`) non-sticking across repeated open/dismiss/select cycles.

---

## 4. Visual Parity & Dual-Path (GL vs CPU) Verification Protocol

To prove **100% unchanged visual output** across performance refactorings:

1. **Deterministic CPU Offscreen Golden Suite (`SoftwareImageType`)**:
   - Standardized 32-artifact golden set (26 byte-exact SHA-256 deterministic gates covering R2 8 panels, v3.7 audit panels, TrackCard P05 5 live-audio workspaces, Pure-Meter Hide 5 stages, Polar Radar 48-panel Light sheet, WovenScope 10-panel GL/CPU sheet, Winamp SMTC deck, and 12-theme `palette_golden_12.txt` RGBA vectors).
   - **Gate**: `maxByteDiff == 0` (`SHA-256` exact match) across all deterministic reference artifacts.
2. **GL Direct (`GlDirectRenderer`) vs CPU Fallback (`paintLegacyContent`) Alignment**:
   - Render each of the 11 `GlDirectModuleBase` modules with identical `FrameSnapshot` into:
     - (A) Cloaked offscreen WGL `GL_RGBA8` FBO via `GlDirectRenderer` (`glReadPixels` top-down flipped);
     - (B) `juce::Image(ARGB, SoftwareImageType{})` via `paintLegacyContent`.
   - **Gate**: Both paths produce valid non-blank active waveforms/spectra/trails within `getGlCanvasBounds()`, with matching active-pixel coverage and zero GL errors (`glGetError() == GL_NO_ERROR`).
3. **GL Hardware-Scissor Absence Guard (Self-Clipping Invariant)**:
   - Surround each `GlDirectModuleBase` module inside a larger offscreen FBO with a `32 px` sentinel guard band (`RGBA = 0x12, 0x34, 0x56, 0xFF`) while feeding `+18 dBFS` clipped overdrive audio (`X-Y` rings, `VisualStage` 3D wireframe/torus, `Oscilloscope` thick glow polylines, `WovenScope` strands), and also inspect raw `VertexStream::vertices` coordinates.
   - **Gate**: **Exact `0` modified pixels** in the sentinel guard band outside module/canvas bounds.
4. **Appearance Generation Cache Invalidation Guard**:
   - Paint modules in `SkinId::pinkXP` + `ThemeId::blackPink`, then switch to `SkinId::neon` + `ThemeId::paperGrey` **without** resizing or feeding new audio frames, and trigger one paint.
   - **Gate**: `0` stale pixels compared against a fresh cold-constructed instance (`maxByteDiff == 0`).

---

## 5. Performance, Frame-Pacing & Memory/Handle Leak SLAs

All performance gates are measured on **Release + LTO** (`/O2 /Ob3 /GL /LTCG`) at **4K @ 150% DPI** (`2560x1392` logical -> `3840x2088` physical RGBA8):

| Metric / Workload | Hard SLA Ceiling | Target Goal | Verification Binary |
|---|---|---|---|
| **Audio Thread `processBlock` / `pushStereo` (512 smp @ 48kHz, all 6 Kinds active)** | `<= 0.15 ms` p99; **0 locks, 0 heap allocs, 0 syscalls** | `<= 0.08 ms` p99 | `perf_audit_bench` / DSP torture |
| **234-Combo Sweep (6 Skins x 13 Themes x 3 Backdrops, 4 active meters)** | Worst combo `<= 4.50 ms/frame` | Worst combo `<= 2.50 ms/frame` | `Y2Kmeter_perf_audit_bench` (Bench C3) |
| **Fullscreen 4K `SystemMonitorModule` (`3840x2088` phys) 1-Card Dirty Repaint** | `<= 3.50 ms` across all 6 skins; `GlSafeComponentImageCache == nullptr` | `<= 2.00 ms` | `Y2Kmeter_perf_audit_bench` (Bench B) |
| **Perler Bead Overlay (`1200x900`, 67.5k beads @ 1.5x DPI) Clipped Blit** | `<= 1.00 ms/frame` | `<= 0.50 ms/frame` | `Y2Kmeter_perf_audit_bench` (Bench A) |
| **All Active Modules Individual `onFrame + buildGlSnapshot` / Paint (`--gap04`)** | Each `<= 1.50 ms/frame` mean (`p95 <= 2.50 ms`); settled silent `<= 0.10 ms` | Each `<= 0.80 ms/frame` mean | `Y2Kmeter_perf_audit_bench` (Bench 5 & 6) |
| **GPU 4K Batched ToyBox Pass (400 Party Emojis, `3840x2088` FBO)** | CPU submit `<= 0.25 ms`, GPU `GL_TIME_ELAPSED <= 0.25 ms` | CPU `<= 0.15 ms`, GPU `<= 0.10 ms` | `Y2Kmeter_toybox_bench` (Bench 1) |
| **GPU 4K 9-Module GL Direct + 2x SSAA + Skin FX + OpacityPass** | CPU submit `<= 1.50 ms`, GPU `<= 2.50 ms` across all 6 skins | CPU `<= 0.80 ms`, GPU `<= 1.80 ms` | `Y2Kmeter_toybox_bench` (Bench 6) |
| **60Hz Frame Pacing Stability (`59.95Hz` / `60Hz` / `144Hz` / `32Hz` RDP)** | `100%` VBlank dispatch at `59.95Hz@60cap`; `0` degradation on single miss | Exact `0` negative credit debt | `Y2Kmeter_perf_pacing_test` |
| **Multi-Hundred-Cycle Churn Soak (Working Set / GDI / USER / HubRef)** | Post-warmup Working Set drift `< +24 MB`; GDI delta `<= 8`; USER delta `<= 4`; **HubRef `== 0`** | `0` steady-state handle drift | `Y2Kmeter_extreme_torture_test` (T05) |

---

## 6. Abnormal & Extreme Edge-Case Torture Matrix (`Y2Kmeter_extreme_torture_test`)

### 6.1 Pathological Audio & DSP Torture (`T02`)

| Case | Adversarial Stimulus | Enforced Invariant |
|---|---|---|
| **Non-Finite Poison** | Single-sample & full-block `quiet_NaN`, `signaling_NaN`, `+Inf`, `-Inf` on L-only, R-only, and L+R | Zero `NaN`/`Inf` in `FrameSnapshot`, `BandSplitter`, `SibilanceDetector`, `HarmonicPitchEngine`, `MultiResSpectrogramEngine`, `OscilloscopeSync`, `TempoEstimator`, `KeyEstimator`, or `sampleEqGraphCurve`; full finite recovery within `<= 3` clean blocks |
| **Denormal Flood** | `1e-42f` alternating subnormal samples across 500 blocks | No x86 denormal CPU stall (`< 4.0x` normal sine block time) |
| **DC Offset & Huge Spikes** | Constant `+1.0f` / `-5.0f` DC + `+/-1e6f` (`+120 dBFS`) impulses | Zero out-of-bounds LUT index, zero `log10(0)` poison, zero out-of-canvas GL vertices |
| **Silence-Blast-Silence** | Silence -> `0 dBFS` multi-tone/noise blast -> 6s digital silence | Clean integrated loudness/DR reset & finite decay across all modules |
| **Sample-Rate Extremes** | `8000, 11025, 22050, 44100, 48000, 88200, 96000, 176400, 192000, 384000 Hz` | Zero filter blowup (`BandSplitter` clamps crossover `< 0.49 * fs` at `8 kHz`); `OscilloscopeSync` & `MultiResSpectrogram` remain finite at `384 kHz` |
| **Block & Channel Extremes** | Block sizes `0, 1, 2, 3, 17, 63, 64, 257, 512, 4096, 16384, 65536` + jittered prime sizes; `0, 1, 2, 6, 8` channels + hot `prepareToPlay` | Zero buffer overrun or null channel-pointer dereference |

### 6.2 Window, OpenGL & UI Concurrency Storms (`T03`)

| Case | Adversarial Stimulus | Enforced Invariant |
|---|---|---|
| **`1x1..8K` Resize Storm** | Rapid oscillations across `1x1`, `16x16`, `360x900`, `1120x680`, `3840x2160`, `7680x4320` | Zero zero-dimension image crash; `GlSafeComponentImageCache` auto-bypasses `>2Mpx` and re-engages `<2Mpx`; valid non-overlapping module bounds |
| **Cloaked GL Pop-Out/Dock Storm** | 40 live pop-out -> audio frame dispatch -> async dock cycles across `Spectrogram3D`, `Oscilloscope`, `Spectrum`, `StereoMap`, `SystemMonitor` | Zero `0xc0000409` / UAF, `0` leaked floating windows, all 6 `AnalyserHub::Kind` active flags return to `false` on Editor teardown |
| **Style/Theme/Lang/DPI Storm** | Rapid permutations across 6 Skins, 13 Themes, 4 Backdrops, 8 Languages, `1.0x..2.0x` UI scale + live `ModuleControlDrawer` & `PalettePanel` | Zero stack overflow, zero stale `getAppearanceGeneration()` cache pixels, zero stuck popups |
| **Live Dual-OpenGL Winamp & Texture-Cache Rehash Watchdog (`Y2KM_TEST_MODE=0`)** | Real desktop `PluginEditor` + `FloatingModuleWindow` dual `OpenGLContext`s (`DWMWA_CLOAK`), 3-cycle `WinampModule` add/80ms-autoPlay/SMTC/close, >320 distinct `SoftwareImageType` texture uploads + background-thread `Image` destruction across `CachedImageList` rehash (`101->202->404`) & LRU eviction, and all-module live GL sweep under 4.5s `DbgHelp` `StackWalk64` watchdog | Zero `MessageManager::Lock` / `CachedImageList` self-deadlock or ABBA lock inversion, zero `0xc0000005` `ImagePixelData` UAF, UI message pump latency `< 4.5 s` across all stages |
| **Stage 2 Video Export Unclicked Progress, Milkdrop 18-Tag Filter & Steam-Overlay Pop-Out GL Parity (`Y2Kmeter_stage2_regression_test`)** | (1) `ExportVideoDialog` 1080p MP4 export under continuous `1 ms` timer + `callAsync` `QS_POSTMESSAGE` saturation with zero mouse clicks; (2) `9,921`-preset `MilkdropPresetTagTable` + pure-C++17 `.milk` content parser + `MilkdropModule` 18-tag `ALL`/`ANY` filter UI & bounded navigation; (3) Pop-out of all 11 `GlDirectModuleBase` modules + `MilkdropModule` under simulated `GameOverlayRenderer64.dll` (`setSteamOverlaySimulationForTest(1)`) + `3840x2160` 4K stationary-hover frame build | Continuous 30 Hz synchronous `performAnyPendingRepaintsNow()` progress advance (`0` clicks) & `< 500 ms` cancel; `0` FNV-1a collisions & `100%` `9,921`-preset tag coverage; `100%` hardware `OpenGLContext` + SwapChain-Free `IDCompositionSurface` parity (`0` `SwapBuffers` / `IDXGISwapChain` / 240p CPU fallback) & `< 8.0 ms` combined 3-module 4K build |
| **All-Module x 6-Skin Orthogonal Toybox Click Matrix & Hold-Read Decoupling (`Y2Kmeter_toybox_orthogonal_matrix_test`)** | All 22 surviving `ModulePanel` classes x 6 visual skins (`132` combinations) rendered onto isolated `SoftwareImageType` overlay canvases under a single fixed `ThemeId::aquaPearl`, plus 22-module toggle/persistence round-trips, 9-module hold-read/3D-orbit/key-audition checks while Toybox is OFF, child-control hit exclusions, and popped-out `FloatingModuleWindow` routing | `132/132` non-empty click overlays, **`6/6` pairwise-distinct overlay geometry/physics pixel hashes per module** under identical palette colours, `0` leaked actors after TTL, `100%` hold-read/orbit/key preservation when Toybox is OFF, and `0` child-control misfires |

### 6.3 Corrupted File, Archive, Bitmap, QuickJS & Network Torture (`T04`, `T06`, `T07`)

| Case | Adversarial Stimulus | Enforced Invariant |
|---|---|---|
| **Corrupt & Oversized XML** | 0-byte, truncated, random binary, UTF-16LE/BE BOM, >1 MB oversized XML, 1,500-depth nested tags, `NaN`/`999999` attributes | Clean rejection or clamped fallback; failed `applyWorkshopPresetPackage` rolls back atomically without mutating active theme/backdrop |
| **Malformed Shortcodes** | Flipped CRC16, truncated Base64/deflate, future version `Y2K-SET://99-`, `Y2K-WKS://S0`, 512 KB noisy binary/CJK text | Deterministic rejection in `< 50 ms`, zero crash or OOM |
| **Malicious Archives & Zip-Bombs** | `../../evil.dll` & `C:\evil.png` traversal, `.exe`/`.dll` entries, `>64 MB` uncompressed high-ratio zip-bomb | Rejected atomically by `isSafeRelative*Path`, `isValidWinampSkinArchive`, and `unpackPackageZipToDirectory` before writing outside target root |
| **Corrupt Bitmaps & `.wmz` QuickJS** | Truncated/RLE-corrupt/negative-height/`32768x32768` BMPs, broken GIF89a, unescaped `.wms` XML, `.wmz` QuickJS `launchURL`/`openURL` & heavy loops | Safe rejection/bounds clamping; external URLs 100% blocked (`blockedUrlCount >= 1`) |
| **Loopback Network Faults** | Local `127.0.0.1` server returning HTTP `500`, `404`, truncated `206`, garbage body, TCP RST, and 8s tarpit | Non-blocking clean failure; `PluginTelemetrySession::cancelAndJoin` `< 800 ms`; `WinampRadioStreamSource::stopStream` `< 50 ms`; `Y2KWorkshopWeb::shutdown` clean join |
| **8-Language `.lang` Integrity** | Full scan of `en`, `zh-CN`, `zh-TW`, `ja-JP`, `ko-KR`, `ru-RU`, `es-ES`, `pt-BR` | Valid UTF-8, **0 duplicate source keys**, **0 empty translations**, full core surface key coverage |
