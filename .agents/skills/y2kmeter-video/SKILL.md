---
name: y2kmeter-video
description: Render deterministic, zero-FFmpeg Y2K audio visualizer videos and transparent HUD overlays over music videos using the Y2Kmeter headless CLI. Includes 12 curated color-graded visual looks, 13 battle-tested layout presets, and an aesthetic color-grading methodology so both simple/older LLMs and multimodal agents produce stunning videos on the first try.
---

# Y2Kmeter Headless AI Video Engine Skill

Y2Kmeter renders hardware-accelerated H.264 + AAC `.mp4` audio visualizer videos completely offline with **zero FFmpeg**, **zero GUI windows**, and **zero mutation to the user's desktop settings**. It natively decodes MP3/WAV/FLAC/M4A/OGG/MP4 audio and natively composites transparent glowing Y2K meters on top of any background `.mp4` music video or `.png`/`.jpg` image.

---

## 1. Locate or Install `y2kmeter`

Check if `y2kmeter` is already available before downloading:

- **Windows**: check `y2kmeter` on `PATH` (resolves `y2kmeter.com` console shim next to `Y2Kmeter.exe`), or check `%LOCALAPPDATA%\Y2Kmeter\cli\y2kmeter.com`, or `C:\Program Files\iisaacbeats.cn\Y2Kmeter\y2kmeter.com`.
- **macOS**: check `y2kmeter` on `PATH`, `~/.local/bin/y2kmeter`, `~/Applications/Y2Kmeter.app/Contents/MacOS/Y2Kmeter`, or `/Applications/Y2Kmeter.app/Contents/MacOS/Y2Kmeter`.

If not installed, install without admin/UAC:
- **Windows (Portable, zero UAC)**:
  ```powershell
  irm https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/install.ps1 | iex
  ```
  (Or via Scoop: `scoop install https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/scoop/y2kmeter.json`)
- **macOS (Zero sudo / Homebrew)**:
  ```bash
  curl -fsSL https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/install.sh | bash
  # or: brew install --cask y2kmeter
  ```

Verify with `y2kmeter --version`.

---

## 2. Fast Path (Recommended for Simple / Older / Text-Only Models)

**You do NOT need to write custom `job.json` or hand-pick colors to get a pro-grade result.**
Just choose **1 Look (`--look`)** from Table A + **1 Preset (`--preset`)** from Table B (or omit `--preset` to let Y2Kmeter pick the optimal layout automatically!):

```bash
# 1) Overlay cool Y2K cyber HUD on top of a music video (auto extracts audio, auto fits 4:3/16:9, auto parses Artist & Title from filename!):
y2kmeter render --bg-video "Artist - Song (Official Music Video).mp4" --look cyber_pink --out "output_mv.mp4"

# 2) Same MV, but vertical 9:16 for Douyin / TikTok / Shorts:
y2kmeter render --bg-video "Artist - Song.mp4" --format 9x16 --preset mv_vertical_hud --look acid_chrome --out "shorts.mp4"

# 3) Audio-only MP3/WAV/FLAC -> Full-canvas 16:9 visualizer (no background video needed):
y2kmeter render --audio "beat.mp3" --preset rave_stage --look redline_rave --out "beat_mv.mp4"
```

> **Why this 1-liner is foolproof even without vision inspection:**
> - `--bg-video` automatically switches to transparent HUD mode, dims the video to the look's calibrated level (`~0.20`), hides opaque module backplates, and pulls audio directly from the MP4.
> - `--bg-fit` defaults to **`auto`**: matching 16:9 videos fill edge-to-edge (`cover`), while 4:3 or vertical source videos automatically switch to `contain` so performers' heads/faces are **never chopped off**, while the left/right HUD columns frame the pillarboxes!
> - Omitting `--preset` with `--bg-video` automatically picks `mv_cyber_cinema` (16:9 flagship 10-module open-center cinema frame), `mv_vertical_hud` (9:16), or `mv_square_frame` (1:1).
> - `--look` sets Skin + Skin Variant + Theme + unified `colorMap` across **every module** simultaneously, preventing clashing colors.
> - Omitting `--title` / `--artist` automatically cleans the filename (strips `(Official Music Video)`, `[4K]`, etc.) and splits `Artist - Title` cleanly into the Track Card, hiding blank BPM/Key badges.

### Table A — 12 Curated Visual Looks (`y2kmeter looks`)

Pick ONE `--look` by matching the song's genre / mood (forgiving mood aliases like `--look cyberpunk`, `--look phonk`, `--look lofi`, `--look cute` also work!):

| `--look` slug | Skin + Palette | Unified `colorMap` | Default Dim | Best Genres / Moods | Visual Signature |
|---|---|---|---|---|---|
| `cyber_pink` | `neon` + `black_pink` | `Dual Accent` | `0.20` | K-Pop, dance, hyperpop, cyberpunk, electro, "cool" | Flagship neon hot-pink & cyan glowing HUD on pitch black |
| `acid_chrome` | `chrome` (mercury) + `cyber_lilac` | `Dual Accent` | `0.22` | Trap, rage, hip-hop, Y2K streetwear, future bass | Brushed millennium liquid metal with lilac/acid-cyan glow |
| `midnight_vcd` | `midnight_vcd` (signature palette) | `Dual Accent` | `0.20` | R&B, city pop, Cantopop, synthwave, night mood | 2000s late-night VCD player aesthetics |
| `redline_rave` | `redline` + `crimson_noir` | `Inferno` | `0.22` | Phonk, drill, techno, metal, hardstyle, rave | Aggressive tactical crimson HUD with blazing Inferno meters |
| `crt_hacker` | `crt` + `jungle` | `Phosphor` | `0.25` | Breakcore, glitch, IDM, hacker, experimental | Scanline CRT monitor phosphor green terminal vibe |
| `ice_y2k` | `chrome` (ice) + `aqua_pearl` | `Ice` | `0.22` | Ambient, dream pop, ballad, chill, winter | Crisp frosty silver-aqua chrome, clean & ethereal |
| `dolphin_dream` | `dolphin_deck` (signature palette) | `Plasma` | `0.22` | Vaporwave, future funk, Frutiger Aero, ocean, anime | Glossy translucent Y2K aero deck with Plasma silk ribbons |
| `basement_rave` | `basement_rave` (signature palette) | `Heat` | `0.22` | DnB, UKG, dubstep, warehouse club, underground bass | Raw underground rave flyer grit with hot thermal energy |
| `purikura_pop` | `purikura` (signature palette) | `Dual Accent` | `0.24` | J-Pop, idol, kawaii future bass, cute electro | Tokyo 2000s sticker-booth playful pop chrome |
| `minidv_indie` | `mini_dv` (signature palette) | `Theme` | `0.18` | Indie, lo-fi, acoustic, skate/vlog, live camcorder | Raw Mini-DV viewfinder frame with light dimming |
| `pixel_classic_pink` | `pixel_classic` + `black_pink` | `Dual Accent` | `0.22` | Chiptune, 8-bit, OG Y2Kmeter classic, retro game | Iconic hard-edge pixel classic chrome in Black Pink |
| `studio_noir` | `modern` + `void_grey` | `Ice` | `0.22` | Mastering, podcast, minimal techno, monochrome | Clean dark studio telemetry with razor-sharp Ice accents |

### Table B — 13 Curated Layout Presets (`y2kmeter presets`)

| `--preset` slug | Aspect | Mode | Best Use Case |
|---|---|---|---|
| `mv_cyber_cinema` *(default w/ 16:9 bg)* | `16x9` | Video Overlay | **Flagship 10-module cinema frame**: Liquid Chrome, 3D Cyber Grid, Orbital Ring, 4D Hypercube, Boombox Speakers, Mirrored Spectrum & Cyber Loom around a **66%×77% open center window** |
| `mv_hud_overlay` | `16x9` | Video Overlay | Lighter 5-module HUD (Track Card, LED VU, Polar Ring, Mirrored Spectrum, Lissajous) |
| `mv_cinema_frame` | `16x9` | Video Overlay | 7-module symmetrical edge telemetry (adds Loudness + Stereo Field + Prism Kaleido) |
| `mv_bottom_dock` | `16x9` | Video Overlay | Minimal lower-third dock keeping ~78% of MV completely unobstructed |
| `mv_floating_pure` | `16x9` | Video Overlay | **Zero-chrome borderless floating meters** (`pure_meter: true` auto-enabled) |
| `mv_vertical_hud` *(default w/ 9:16 bg)* | `9x16` | Video Overlay | Vertical Shorts/Reels/Douyin HUD with wide open center window (25%–73%) |
| `mv_square_frame` *(default w/ 1:1 bg)* | `1x1` | Video Overlay | Square Instagram/NetEase MV overlay with open center stage |
| `studio_showcase` *(default 16:9 audio)* | `16x9` | Full Canvas | Flagship full-canvas Y2K desk (Track Card, Liquid Chrome, Mirrored Spectrum, Polar Ring, Cyber Loom, Lissajous, 3D Cyber Grid) |
| `rave_stage` | `16x9` | Full Canvas | High-impact club/rave centerpiece: giant **Vortex Tunnel** + Star-Ring Liquid Chrome + Subwoofers + wide Mirrored Spectrum |
| `retro_console` | `16x9` | Full Canvas | Dense 8-module retro hardware analyzer wall (Spectrogram + 3D Joy Ridges + LED Spectrum + VU + Loudness + Stereo Field) |
| `cyber_vertical` *(default 9:16 audio)* | `9x16` | Full Canvas | Full-bleed vertical beat MV for Shorts / TikTok / Douyin |
| `square_album` *(default 1:1 audio)* | `1x1` | Full Canvas | Full-bleed square album cover visualizer |
| `minimal_bar` | `16x9` | Full Canvas | Clean minimalist 3-panel strip (Editorial Track Card + Glow Spectrum + Silk Ribbon) |

---

## 3. Standard 4-Step Workflow (Preview First When Possible!)

1. **Inspect live capabilities** (lightweight first, fetch per-module params only if customizing `job.json`):
   ```bash
   y2kmeter looks --json
   y2kmeter presets --json
   y2kmeter schema --summary
   y2kmeter schema --module spectrum   # exact reflected ParamDef table for any module
   ```
2. **Validate before rendering** (probes audio & background video resolution/fps/duration in <100ms):
   ```bash
   y2kmeter validate --bg-video "mv.mp4" --look cyber_pink
   # or with custom spec:
   y2kmeter validate --spec job.json
   ```
3. **Render a fast WYSIWYG preview PNG (<1s)** (if your agent has vision capability, inspect it before running the full MP4!):
   ```bash
   y2kmeter preview --bg-video "mv.mp4" --look cyber_pink --filmstrip 4 --out preview.png
   ```
   Visual checklist:
   - Meters are vivid, active, and readable over the video;
   - Subject's head/face in `background_video` is unobstructed and uncropped;
   - All modules share a coherent color palette without visual clutter or overlap.
4. **Render the final MP4**:
   ```bash
   y2kmeter render --bg-video "mv.mp4" --look cyber_pink --out output.mp4
   # (Tip: add --quality web for ~10 Mbps social-media size, or leave default ~24 Mbps high quality)
   ```
   Stdout emits JSONL events (`start`, `progress`, `done`). Always report the output `.mp4` path, resolution/fps/duration, file size, and the `short_code` (`Y2K-SET://1-...`) from the `done` event so the user can also paste the layout into desktop Y2Kmeter.

---

## 4. Visual Aesthetic & Color-Grading Methodology (For Custom Layouts)

When crafting custom `job.json` layouts, follow these 5 proven rules to achieve high-taste underground Y2K visuals (and avoid "AI slop" layouts):

### Rule 1 — 60-30-10 Color Cohesion (Single Palette Spine)
- **NEVER assign random colors or `Rainbow` to multiple modules.** Visually stunning frames use **ONE skin + ONE theme + ONE primary `colorMap`** across the entire canvas:
  - **60% Dark Anchor**: deep canvas / slightly dimmed MV footage (`background_dim: 0.18–0.25`) so glowing traces pop effortlessly.
  - **30% Primary Hue**: Skin chrome + primary theme accent (e.g. Neon Hot Pink, Cyber Lilac, Tactical Crimson, Phosphor Green).
  - **10% Secondary Counter-Accent**: `Dual Accent` colorMap automatically maps low/mid/high energy cleanly between the theme's two complementary accents without muddying into rainbow soup.
- **Shortcut**: Include `"look": "cyber_pink"` (or any of the 12 looks) inside `style` even in a custom `job.json` — Y2Kmeter automatically propagates that look's cohesive `colorMap` to every module before applying any per-module overrides!

### Rule 2 — Underground Y2K / Glitch / Hard-Edge Identity (Anti-SaaS)
- Y2Kmeter looks best when embracing tactile **hardware / cyber / millennium aesthetics** (`neon`, `chrome` mercury, `midnight_vcd`, `redline`, `pixel_classic`, `crt`, `dolphin_deck`, `mini_dv`) with sharp contrast and expressive kinetic geometry.
- Avoid sterile all-grey bar charts unless the user explicitly asks for `"minimal"` or `"studio"` (`studio_noir` + `minimal_bar`).

### Rule 3 — MV Background Video Framing & Contrast Discipline
- **Aspect-Aware Framing**: Keep `"background_fit": "auto"` (default). On 16:9 sources it fills cleanly (`cover`); on 4:3 or vertical sources it uses `contain` so subjects are never cropped, and your left/right HUD columns turn the side pillarboxes into a sleek cinema frame!
- **Dimming Sweet Spot**:
  - Dark / moody night MV -> `background_dim: 0.14–0.20`
  - Normal / colorful MV -> `background_dim: 0.20–0.25`
  - Bright white / daylight MV -> `background_dim: 0.28–0.36`
- **Hollow Translucent HUD**: Always keep `"module_backplate": false` over video backgrounds so footage breathes behind the meters. Choose `"module_chrome": true` for cyber HUD frames, or `"pure_meter": true` for frameless floating glow.
- **Sacred Open Center**: On video overlays, leave the central **60%–70% width × 65%–77% height** completely empty so singers, choreography, and cinematography remain the star.

### Rule 4 — Kinetic Visual Hierarchy (Hero + Flanks + Anchor)
Balance every layout across 4 visual roles instead of repeating similar bar meters:
1. **Motion Heroes** (sculptural / 3D focal energy): `visual_stage` (`Orbital Ring`, `Wireframe 3D` with `4D Hypercube`, `Vortex Tunnel`, `Prism Kaleido`), `liquid_chrome` (`Original liquid` / `Star ring`, `Iridescent film`), `spectrogram3d` (`Cyber Grid` / `Joy Ridges`, `Auto Orbit`), `stereo_speakers` (`Boombox` / `Car subwoofers`).
2. **Wide Horizontal Anchors** (bottom or middle sweep): `spectrum` (`fillStyle: "Mirrored"` or `"Glow"` or `"LED"`) paired with `woven_scope` (`stylePreset: "Cyber Loom"` or `"Silk Ribbon"`).
3. **High-Frequency Micro-Detail** (snappy transient texture): `oscilloscope` (`Waveform` with `waveSyncMode: "Pitch"`, or `Lissajous`), `vu_meter` (`Bar` + `LED ladder` + `Glow`), `stereo_field`.
4. **Identity Anchor**: `track_card` (`Compact Bar` + `Y2K CD-ROM` for MV overlays; `Studio Plate` or `Poster Hero` + `Spinning Vinyl` for full-canvas).

### Rule 5 — Anti-Patterns to Avoid
- **Avoid `tempo_key` in short clips (<15s) or early preview timestamps**: real-time BPM estimation needs several beats to lock and may show `---` early on. Use `vu_meter` (`LED ladder`) or `loudness` for immediate frame-1 energy.
- **Avoid `colorMap: "Rainbow"` on multiple modules**: clashes with skin chrome and video grading.
- **Avoid opaque boxes over video faces**: never place modules in the center cell of an MV overlay or set `module_backplate: true` over faces.
- **Avoid guessing param names**: if customizing beyond presets/looks, check `y2kmeter schema --module <type>` (though the CLI also accepts common forgiving aliases like `color`, `mode`, `style`, `shape`, `material`).

---

## 5. Compatibility Guarantees (Safe Across Shells & Models)

- **Zero FFmpeg / zero external DLL downloads required** (uses native Windows Media Foundation / macOS AVFoundation hardware H.264/AAC).
- **PowerShell 5.1 / UTF-8 BOM safe**: JSON specs written with UTF-8 BOM (e.g. `Out-File -Encoding UTF8`) are parsed cleanly.
- **Stdin specs**: pass `--spec -` to pipe JSON directly without temp files (`cat job.json | y2kmeter render --spec - --out out.mp4`).
- **Forgiving JSON & flags**: supports both canonical nested `job.json` AND flat root keys (`bg_video`, `look`, `preset`, `duration`, `aspect_ratio`, `resolution`, `fps`, `modules`), `16:9`/`9:16`/`1:1` format strings, `720p` auto-upgraded to `1080p`, arbitrary `fps` auto-snapped to `30/60/120`, `~/` home paths, CJK / space paths, and common module aliases (`polar`, `vu`, `card`, `3d_spectrogram`, `speakers`, `chrome`, `woven`, `scope`).
- **Concurrent safe**: runs headless alongside an open desktop Y2Kmeter without conflicts or touching `%APPDATA%` user settings.

---

## 6. Custom `job.json` Reference Example (4×4 Cyber Cinema Grid Over MV)

```json
{
  "audio": { "path": "I:/path/to/Artist - Song (Official Music Video).mp4" },
  "video": {
    "format": "16x9",
    "resolution": "1080p",
    "fps": 60,
    "quality": "high",
    "background_video": "I:/path/to/Artist - Song (Official Music Video).mp4",
    "background_fit": "auto",
    "background_dim": 0.20,
    "backdrop": "transparent",
    "backdrop_visibility": {
      "canvas_backdrop": false,
      "module_chrome": true,
      "module_backplate": false,
      "module_guides": true
    }
  },
  "style": {
    "look": "cyber_pink"
  },
  "metadata": {
    "title": "Song",
    "artist": "Artist"
  },
  "layout": {
    "kind": "grid",
    "padding": 12,
    "gap": 8,
    "rows": ["15%", "31%", "31%", "23%"],
    "cols": ["17%", "33%", "33%", "17%"],
    "items": [
      { "type": "track_card",      "row": 0, "col": 0, "params": { "style": "Compact Bar", "coverStyle": "Y2K CD-ROM" } },
      { "type": "liquid_chrome",   "row": 1, "col": 0, "params": { "lcShape": "Original liquid", "lcMaterial": "Iridescent film" } },
      { "type": "visual_stage",    "row": 2, "col": 0, "params": { "polar_mode": "Orbital Ring" } },
      { "type": "stereo_speakers", "row": 3, "col": 0, "params": { "speakerModel": "Boombox", "speakerMeters": true } },
      { "type": "vu_meter",        "row": 0, "col": 3, "params": { "meterType": "Bar", "barDialStyle": "LED ladder", "barFinish": "Glow" } },
      { "type": "spectrogram3d",   "row": 1, "col": 3, "params": { "renderStyle": "Cyber Grid", "cameraPreset": "Auto Orbit" } },
      { "type": "visual_stage",    "row": 2, "col": 3, "params": { "polar_mode": "Wireframe 3D", "polar_wireShape": "4D Hypercube" } },
      { "type": "oscilloscope",    "row": 3, "col": 3, "params": { "displayMode": "Waveform", "waveSyncMode": "Pitch" } },
      { "type": "spectrum",        "row": 3, "col": 1, "params": { "fillStyle": "Mirrored" } },
      { "type": "woven_scope",     "row": 3, "col": 2, "params": { "stylePreset": "Cyber Loom", "seamStyle": "Crisp" } }
    ]
  }
}
```
