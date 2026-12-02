# Visuals

Graphics are **per player and never synchronised**: nothing here touches game data, plugins or
the co-op compatibility check, so every friend can pick a different tier (or none) and still
play together.

| Tier | What it gives | Cost to set up | Status |
|---|---|---|---|
| 0 — DLDSR | Supersampled image downscaled by the tensor cores: clean edges, sharp distance. Best "AI" image quality an unmodified D3D9 game can get. | NVIDIA Control Panel, 2 minutes | Works today |
| 1 — Remaster layer | ReShade 6.8 (Fallout-faithful): dual-layer MXAO + Screen-Space Indirect Lighting (SSIL bounce light), ray-marched SSR reflections, soft bloom, depth sharpening, debanding — preserving Fallout 3's original color palette | `scripts\setup-visuals.ps1` | Ready |
| 2 — Path tracing | RTX Remix: real path-traced lighting, shadows and reflections; DLSS Super Resolution + Ray Reconstruction (Frame Generation on RTX 40/50) | A port of New Vegas RTX to Fallout 3 — a project of its own | Planned (below) |

What is **not** possible: DLSS on the normal renderer. DLSS needs motion vectors and a modern API;
Fallout 3's D3D9 renderer has neither, and no injector adds them. Real DLSS comes only with tier 2,
where Remix replaces the renderer. Bethesda announced an official Fallout 3 remaster in July 2026
(no date); this mod targets the 2008 game.

## Tier 0 — DLDSR (every NVIDIA RTX player)

1. NVIDIA Control Panel → *Manage 3D settings* → *DSR – Factors*: tick **DL 2.25x** (and 1.78x).
   *DSR – Smoothness*: 33 % to 50 % (lower is sharper).
2. Fallout 3 launcher → Options: pick the new resolution (e.g. 2880×1620 on a 1080p screen),
   **Antialiasing: Off** (DLDSR replaces it, and ReShade needs it off), Anisotropic 15×.
3. Keep the frame rate at 60 (Fallout 3's physics misbehave above 60 fps; V-sync on or an
   NVIDIA frame cap of 60).

## Tier 1 — the Remaster layer (ReShade)

```powershell
scripts\setup-visuals.ps1            # install (safe to re-run)
scripts\setup-visuals.ps1 -Remove    # back to vanilla
```

The script takes `ReShade32.dll` out of the official ReShade 6.8.0 setup archive without running
it, downloads the shaders from their authors at pinned commits, and checks every download against
a pinned SHA-256. It refuses to overwrite a `d3d9.dll` it did not install (an ENB, another ReShade,
RTX Remix), and keeps your preset if you tuned it (`-ResetPreset` restores the defaults).

Effects in `visuals\FO3Coop-Remaster.ini`, in order:

| Effect | Shader | Why |
|---|---|---|
| MXAO + SSIL | qUINT (`MXAO_ENABLE_IL=1`, `MXAO_TWO_LAYER=1`, `MXAO_SMOOTHNORMALS=1`) | Dual-layer contact shadows under and between objects plus real screen-space indirect bounce light on smoothed 2008 geometry — keeps Fallout 3's original palette intact. |
| SSR | qUINT (`qUINT_ssr.fx`) | Ray-marched screen-space reflections on water, puddles, Vault floors, metal and Power Armor. |
| Bloom | qUINT | Subtle, physically-weighted highlight glow on top of the game's own HDR bloom. |
| DELC_Sharpen | qUINT | Depth-aware sharpening; pairs with DLDSR's downscale. |
| Deband | reshade-shaders | Removes 8-bit banding in skies and fog. |

In game: **Home** opens ReShade, **Scroll Lock** toggles everything for comparison.

First run checklist:
- Enable `DisplayDepth` once: near objects dark, far ones light, the image not upside down. If it
  is wrong, change the `RESHADE_DEPTH_INPUT_*` values at the top of the preset (ReShade's *Global
  preprocessor definitions*), then disable `DisplayDepth` again.
- MXAO also shades the HUD and Pip-Boy a little, because ReShade runs after the game draws its UI.
  If it bothers you, lower `MXAO_SSIL_AMOUNT` or turn MXAO off while in menus.
- Cost: MXAO at quality 2 is the heavy one (~1.5–3 ms on an RTX 3070-class GPU at 1440p).

Optional, also per player: texture and mesh replacers **as loose files or BSAs without an ESP**
change nothing co-op cares about. Anything that adds an `.esp`/`.esm` changes the load order, and
then every player needs the same one.

## Tier 2 — path tracing with RTX Remix (planned)

### Starting point

[New Vegas RTX](https://github.com/Kim2091/New-Vegas-RTX) (Kim2091 and xoxor4d, MIT, released
October 2026) path-traces Fallout: New Vegas through RTX Remix. Remix only understands
fixed-function D3D9, and both Fallouts draw with shaders, so it does not translate draws: it reads
what the engine is rendering and sends it to Remix through the Remix API.

- `d3d9.dll` — a D3D9 proxy that loads the Remix bridge (`d3d9_remix.dll`) behind it and decides
  per draw what is ray traced: world statics as retained instances from the scene graph, land,
  LOD, water, grass, particles, and skinned actors (bone palettes captured from the engine). HUD,
  menus, shadow-map and other off-screen passes stay plain D3D9.
- `fnv_remix_nvse.dll` — an xNVSE plugin, the "engine monitor": loaded cells and references,
  camera cuts, loading screens, the world camera, menus, lights.
- A fork of the Remix runtime (`Kim2091/dxvk-remix`, branch `fnv/main`) with features standard
  Remix releases do not have. Bridge client and server must come from the same build.
- World/view/projection are read from the renderer; lights from the scene's light lists; sun and
  moon follow game time; the game's fog cards are hidden and Remix volumetrics replace them.

New Vegas runs on Fallout 3's engine, two years newer, so most of the renderer's classes
and their logic are shared. What is tied to New Vegas is the glue: fixed addresses for
`FalloutNV.exe` 1.4.0.525, offsets into engine classes, the xNVSE API and New Vegas details (sky
model, Pip-Boy). It does not mention Fallout 3 or Tale of Two Wastelands.

### Port plan (`C:\dev\games\fo3-rtx`, separate from co-op)

1. Fork New Vegas RTX; keep the remix-comp-base framework, the draw routing and the runtime fork.
2. Map every address and class offset the wrapper and the monitor use to `Fallout3.exe`
   1.7.0.3: function matching between the two executables (Ghidra + BSim or Diaphora), cross-checked
   against FOSE's class headers. This is the bulk of the work.
3. Port the engine monitor from xNVSE to FOSE. FOSE has no event dispatch like xNVSE's, so
   reference attach/detach and cell changes need our own hooks (the co-op plugin will need the
   same ones for M2 — share them).
4. Fallout 3 specifics: sky and weather, Pip-Boy 3000 screen and light, DLC worldspaces (The Pitt's
   haze, Point Lookout's fog, Zeta's interiors).
5. Materials: Fallout 3's normal maps keep gloss in alpha like New Vegas's, so the same roughness
   path applies; a PBR texture pass is optional and comes last.

Honest expectations: weeks to months of reverse engineering before the first clean frame, then
per-area fixing. On an RTX 3070 Ti (8 GB) expect 1080p with DLSS Performance at playable rates and
VRAM as the limit; one instance per PC (two Remix instances will not fit in 8 GB). The co-op plugin
and Remix are independent: a player with Remix and one without play together normally.
