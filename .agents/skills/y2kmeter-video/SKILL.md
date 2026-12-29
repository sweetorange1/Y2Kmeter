---
name: y2kmeter-video
description: Render deterministic, zero-FFmpeg Y2K audio visualizer videos and transparent HUD overlays over music videos using the Y2Kmeter headless CLI. Use whenever the user asks to generate an audio visualization video, beat MV, or overlay meters/spectrums onto a song or music video with Y2Kmeter.
---

# Y2Kmeter Headless AI Video Engine Skill

Y2Kmeter renders hardware-accelerated H.264 + AAC `.mp4` audio visualizer videos completely offline with **zero FFmpeg**, **zero GUI windows**, and **zero mutation to the user's desktop settings**. It natively decodes MP3/WAV/FLAC/M4A/OGG/MP4 audio and natively composites transparent glowing Y2K meters on top of any background `.mp4` music video or `.png`/`.jpg` image.

## 1. Locate or Install `y2kmeter`

Check if `y2kmeter` is already available before downloading:

- **Windows**: check `y2kmeter` on `PATH` (resolves `y2kmeter.com` console shim next to `Y2Kmeter.exe`), or check `%LOCALAPPDATA%\Y2Kmeter\cli\y2kmeter.com`, or `C:\Program Files\iisaacbeats.cn\Y2Kmeter\y2kmeter.com`.
- **macOS**: check `y2kmeter` on `PATH` or `/Applications/Y2Kmeter.app/Contents/MacOS/Y2Kmeter`.

If not installed, install without admin/UAC:
- **Windows (Portable, zero UAC)**:
  ```powershell
  irm https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/install.ps1 | iex
  ```
  (Or via Scoop: `scoop install https://raw.githubusercontent.com/sweetorange1/Y2Kmeter/main/packaging/scoop/y2kmeter.json`)
- **macOS (Homebrew Cask)**:
  ```bash
  brew install --cask y2kmeter
  ```

Verify with `y2kmeter --version`.

## 2. Standard 4-Step Workflow (NEVER skip preview!)

1. **Inspect live capabilities** (lightweight first, fetch per-module details on demand):
   ```bash
   y2kmeter presets --json
   y2kmeter schema --summary           # compact overview + full job.json field spec
   y2kmeter schema --module spectrum   # exact reflected params for each module you plan to use
   ```
2. **Compose a `job.json` spec** (or use quick CLI flags for simple jobs).
3. **Validate + visually inspect a preview BEFORE full render**:
   ```bash
   y2kmeter validate --spec job.json
   y2kmeter preview --spec job.json --filmstrip 4 --out preview.png
   ```
   Open `preview.png` and verify:
   - Meters are active, sharp, and high-contrast against the background;
   - If using `background_video`, the center focal subject (e.g. singer/performer) is NOT blocked by opaque boxes;
   - No cramped or overlapping modules. Tweak `job.json` and re-preview if anything looks off.
4. **Render the final MP4**:
   ```bash
   y2kmeter render --spec job.json --out output.mp4
   ```
   Stdout emits JSONL events (`start`, `progress`, `done`). Always report the output `.mp4` path, resolution/fps/duration, and the `short_code` (`Y2K-SET://1-...`) from the `done` event so the user can also paste the layout directly into desktop Y2Kmeter.

## 3. Compositing Over a Background Music Video

Y2Kmeter natively reads both audio AND video frames from an `.mp4` (no FFmpeg needed):
- Pass `"background_video": "<path.mp4>"` (or `--bg-video "<path.mp4>"`). If `audio.path` is omitted, audio is automatically read from `background_video`.
- `video.backdrop` automatically defaults to `"transparent"`, `background_dim` defaults to `0.25`, and `module_backplate` defaults to `false` so glowing meters float cleanly over the video.
- **Design rules for cool MV overlays**:
  - **Check source video aspect ratio first (`validate` reports `background_video.width/height`)**:
    - For **16:9** source video on 16:9 output -> `background_fit: "cover"` fills edge-to-edge cleanly.
    - For **4:3 or vertical** source video on 16:9 output -> prefer **`background_fit: "contain"`** so performers' heads/faces are NEVER cropped, and place flanking HUD modules on the left/right columns to turn the pillarboxes into a cyber cinema frame!
  - **Leave the center open**: use preset `mv_hud_overlay`, `mv_cinema_frame`, `mv_bottom_dock`, `mv_vertical_hud`, OR a custom `grid` layout where the middle cell(s) have no items placed in them!
  - **Bitrate / file size**: default `--quality high` (~24 Mbps for 1080p60) gives studio sharpness; pass `--quality web` (~10 Mbps) or `--bitrate <mbps>` when targeting smaller uploads.
  - **Keep meters crisp over video**: set `background_dim` to `0.18`–`0.35`, `backdrop_visibility.module_backplate: false` (hollow glowing HUD), and either `module_chrome: true` (Y2K/cyber pixel bezels) or `pure_meter: true` (borderless floating visuals).
  - **High-impact visual modules** (always verify exact param names with `y2kmeter schema --module <type>`):
    - `visual_stage` (Polar Radar): `polar_mode` = `Orbital Ring` / `Prism Kaleido` / `Vortex Tunnel` / `Wireframe 3D` / `Gravity Nebula` / `Lissajous Rose`, `polar_color` (`theme_exclusive: true` unlocks skin-matched visuals)
    - `spectrum`: `fillStyle` (`Fill`, `Bar chart`, `Glow`, `Energy`, `LED`, `Mirrored`, `Theme exclusive`), `colorMap`
    - `woven_scope`: `stylePreset` (`Silk Ribbon`, `Cyber Loom`, `DNA Helix`, `Studio OLED`, `Thermal Braid`, `Theme exclusive`), `colorMap`
    - `oscilloscope`: `displayMode: "Lissajous"` + `bandColour: true` (3-band colorized stereo cloud)
    - `waveform`: `colorSource: "Pitch"` + `symmetric: "Symmetric"`
    - `stereo_field`, `spectrogram3d`, `liquid_chrome`, `stereo_speakers`, `vu_meter`, `tempo_key`, `loudness`
    - `track_card`: `style` (`Compact Bar`, `Studio Plate`, `Poster Hero`, `CD Jewel`, `Cassette Tape`, `Editorial Minimal`), `coverStyle` (`Y2K CD-ROM`, `Spinning Vinyl`, `CRT Monitor`, `Square Sleeve`)
  - **High-impact skins**: `neon`, `chrome` (`skin_variant: "mercury"`), `redline`, `midnight_vcd`, `dolphin_deck`, `basement_rave`, `crt`, `glass`, `pixel_classic`.

## 4. `job.json` Reference Example (Custom Grid Over MV Video)

```json
{
  "audio": {
    "path": "I:/path/to/music_video.mp4",
    "start_sec": 0.0,
    "end_sec": null
  },
  "video": {
    "format": "16x9",
    "resolution": "1080p",
    "fps": 60,
    "backdrop": "transparent",
    "pure_meter": false,
    "overlay_opacity": 0.95,
    "background_video": "I:/path/to/music_video.mp4",
    "background_fit": "cover",
    "background_dim": 0.22,
    "backdrop_visibility": {
      "canvas_backdrop": false,
      "module_chrome": true,
      "module_backplate": false,
      "module_guides": true
    }
  },
  "style": {
    "skin": "neon",
    "theme": "black_pink"
  },
  "metadata": {
    "title": "Song Title",
    "artist": "Artist Name"
  },
  "layout": {
    "kind": "grid",
    "padding": 16,
    "gap": 10,
    "rows": ["15%", "55%", "30%"],
    "cols": ["22%", "56%", "22%"],
    "items": [
      { "type": "track_card",   "row": 0, "col": 0, "col_span": 2, "params": { "style": "Compact Bar", "coverStyle": "Y2K CD-ROM" } },
      { "type": "tempo_key",    "row": 0, "col": 2 },
      { "type": "visual_stage", "row": 2, "col": 0, "theme_exclusive": true, "params": { "polar_mode": "Orbital Ring" } },
      { "type": "spectrum",     "row": 2, "col": 1, "theme_exclusive": true },
      { "type": "oscilloscope", "row": 2, "col": 2, "params": { "displayMode": "Lissajous", "bandColour": true } }
    ]
  }
}
```

> Note: Leaving `row: 1` (the `55%` middle band) empty creates a clean open viewport so the background MV shines through unobstructed.
> You can also use `"kind": "rect"` with normalized `[x, y, w, h]` (`0..1`) or pixel coordinates, or `"preset": "mv_hud_overlay"` / `"mv_cinema_frame"` / `"mv_bottom_dock"` / `"mv_vertical_hud"` / `"studio_showcase"`.

## 5. Quick One-Liner (No JSON Needed)

```bash
# Transparent cyber HUD directly over an MV MP4:
y2kmeter render --bg-video "song_mv.mp4" --preset mv_hud_overlay --skin neon --theme black_pink --bg-dim 0.25 --res 1080p --fps 60 --out mv_out.mp4

# Standalone 9:16 vertical beat visualizer from an MP3:
y2kmeter render --audio "beat.mp3" --preset cyber_vertical --skin chrome --format 9x16 --res 1080p --fps 60 --out shorts.mp4
```
