# Third-Party Notices and License Information

**HyperOS Side Slide Prev App** is licensed as a combined work under the
[GNU General Public License v3.0](LICENSE) (`GPL-3.0-or-later`).
Copyright (C) 2026 KonAyame774.

This project is an independent open-source project and is not affiliated with,
endorsed by, or sponsored by Xiaomi Inc. (HyperOS / MIUI) or Apple Inc.

---

## 1. Apache License 2.0 Components & Adaptations

Per Section 4 of the [Apache License, Version 2.0](LICENSES/Apache-2.0.txt),
which is compatible with GPL-3.0, the following copyright notices and change
disclosures are retained:

### Kyant0/AndroidLiquidGlass
- Repository: <https://github.com/Kyant0/AndroidLiquidGlass>
- License: [Apache License 2.0](LICENSES/Apache-2.0.txt)
- Copyright: `Copyright 2025 Kyant`
- Usage & Modifications (2026-12-27):
  - The liquid-glass optics math (rounded-rectangle SDF convex refraction,
    7-band chromatic dispersion, 45° dual-peak edge highlight, inner shadow)
    and damped drag spring behavior in `template/webroot/index.html` were
    ported from AGSL/Compose to standalone WebGL2 GLSL fragment shaders and
    vanilla JavaScript.

### compose-miuix-ui/miuix
- Repository: <https://github.com/compose-miuix-ui/miuix>
- License: [Apache License 2.0](LICENSES/Apache-2.0.txt)
- Copyright: `Copyright 2025, compose-miuix-ui contributors`
- Usage & Modifications (2026-12-27):
  - `template/webroot/index.html` implements an HTML/CSS/JS WebUI referencing
    MIUIX design tokens (light/dark color palettes, typography scale, card and
    control metrics, collapsing TopAppBar, and anchored dropdown behavior) as
    well as floating liquid-glass bar layout conventions.

---

## 2. GPL-3.0 References & Interoperability

### tiann/KernelSU
- Repository: <https://github.com/tiann/KernelSU>
- License: [GNU General Public License v3.0](LICENSE)
- Usage & Modifications (2026-12-27):
  - `template/webroot/index.html` integrates with the KernelSU WebUI JavaScript
    bridge (`window.ksu.exec`), edge-to-edge CSS inset variables
    (`--window-inset-top` / `--window-inset-bottom`), history-stack predictive
    back integration, and floating outer-dock visual parameters (adapted in
    WebGL2/JS, where KernelSU's `FloatingBottomBar.kt` itself derives from
    `compose-miuix-ui` under Apache-2.0).

### 1812z/HyperIsland
- Repository: <https://github.com/1812z/HyperIsland>
- License: [GNU General Public License v3.0](LICENSE)
- Usage:
  - Referenced only for floating bottom-bar capsule proportions and drag-scale
    interaction feel. No source code or binary assets from HyperIsland are
    included in this repository.

---

## 3. UI Inspiration & Runtime ABI Interoperability (No Third-Party Code Included)

### LSPosed/LSPosed
- Repository: <https://github.com/LSPosed/LSPosed>
- Usage:
  - Visual layout inspiration only (status hero card and theme preview page
    structure). No source code, resources, or binaries from LSPosed are
    included in this repository.

### Dr-TSNG/ZygiskNext (HyOS Runtime ABI)
- Repository: <https://github.com/Dr-TSNG/ZygiskNext>
- Usage:
  - `src/zn_hyos_abi.h` contains only minimal clean-room C ABI struct layouts
    and constant definitions required for runtime interoperability with
    Zygisk Next Native API v4 and HyOS Runtime API v1. No Zygisk Next binaries
    or copyrighted header documentation are redistributed in this repository.
