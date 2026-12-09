# Upstream Tracking (Personal Fork)

This repository (`cciacona/xcde-ns2-recomp`) is a personal fork of
[Duck912/xcde-ns2-recomp](https://github.com/Duck912/xcde-ns2-recomp). Because XC:DE's upstream repository is
currently idle while sibling projects continue fixing shared runtime, launcher, setup, and NVN-HLE bugs, this fork
tracks all five related upstreams and pulls verified updates cleanly into `main`.

## Tracked Upstreams

Defined in [config/upstreams.json](../config/upstreams.json):

| Remote | Repository | Purpose |
|---|---|---|
| `upstream` | `Duck912/xcde-ns2-recomp` | Primary XC:DE Switch 2 recompilation upstream |
| `kar-upstream` | `Duck912/kar-ns2-recomp` | Sibling NVN-HLE recomp (shared runtime, launcher, setup, and `nvnhle-*` binary releases) |
| `xc2-upstream` | `weile10000/xc2-ns2-recomp` | Base `fefw-recomp` runtime, memory/media/input fixes, setup/build tooling, and CI |
| `duck-xc2-upstream` | `Duck912/xc2-ns2-recomp` | Sibling Duck912 XC2 NVN-HLE recomp |
| `n2den-upstream` | `Duck912/n2den` | Source repository of NVN-HLE (`src/core/hle/nvn`, `src/video_core/nvn`, `src/video_core/renderer_vulkan/nvn`) |

## Workflow

Initialize git remotes on a fresh clone (uses `--no-tags` on non-primary upstreams):

```powershell
python tools/setup/sync_upstreams.py --init-remotes
```

Fetch all tracked upstreams and inspect new commits + newer `nvnhle-*` releases:

```powershell
python tools/setup/sync_upstreams.py --fetch --status
```

After reviewing and cherry-picking/porting commits from a remote, record the new baseline commit in
[config/upstreams.json](../config/upstreams.json):

```powershell
python tools/setup/sync_upstreams.py --mark <remote-name>
```

A scheduled GitHub Actions workflow ([`.github/workflows/upstream-watch.yml`](../.github/workflows/upstream-watch.yml))
also runs weekly (and on manual dispatch) to post an upstream status summary without modifying `main`.

## Porting Policy

- **Only port shared, non-game-specific fixes** (runtime memory/kernel/media/input fixes, setup/launcher fixes,
  NVN-HLE adapter updates, CI improvements).
- **Skip XC2-specific or KAR-specific features** (e.g. XC2 3D navigation ribbon, party voice subtitle overlay,
  QTE ring smoothing, XC2/KAR game hooks, or `fefw`-only NVN replay changes that do not run under NVN-HLE).
- **Skipped commits intentionally not ported**:
  - `xc2-upstream` `8c630721` (Rust `ureq`/`zip` rewrite across `Cargo.lock`, `mod_import.rs`, `streamline.rs`, `update.rs`):
    kept `xcde`'s existing launcher updater/Streamline helpers untouched to avoid churn across unrelated launcher modules.
  - `xc2-upstream` `111d9f2b` Python prefill portion (`run_prefill` does not exist in `xcde` because NVN-HLE compiles shaders at runtime; the `xc2_boot.cpp` `std::_Exit(2)` fix *was* ported).
  - `xc2-upstream` `cc631690` (`#205`) and `c8f025c7`: XC2 offline shader cache prefill (`run_prefill` does not exist in `xcde`) and `xbc1 v3` shader-cache archive tools (XC:DE compiles shaders at runtime under NVN-HLE).
  - `xc2-upstream` `983f534b`, `1e3f0567`, `e91bca4e`, `56d59bb2`, and `9719f9e1` (`#214`): `fefw`-only NVN replay live output resolution/render-quality scaling, XC2 Path A boot hooks, and `temporal_ffx` FSR DLL path handling (XC:DE renders through `n2den` NVN-HLE).
  - `xc2-upstream` `38db8666` (`#211`): text-input fix for XC2's navigator picker overlay (`Overlay::toggle_picker`), which is an XC2-only feature.
- Every change under `third_party/fefw-recomp/` must be recorded in
  [third_party/fefw-recomp/MODIFICATIONS.md](../third_party/fefw-recomp/MODIFICATIONS.md).
- Run `python tools/ci/check_invariants.py`, `python tools/ci/check_links.py`, `python tools/ci/config_table.py --check`,
  `python tools/ci/check_play_settings.py`, and `python -m unittest discover -s tools/tests -p "test_*.py" -v`
  before pushing.
