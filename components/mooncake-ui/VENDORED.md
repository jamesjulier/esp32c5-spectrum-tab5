# Vendored copy of MooncakeUI

A pinned copy of [MooncakeUI](https://github.com/Forairaaaaa/mooncake-ui) (MIT, `LICENSE` in this
folder), so changes upstream cannot break this build.

- Upstream commit: `6a9caa81d7e653146f651a50481825bb29219621` (2026-11-30)
- Left out: `examples/`, `tests/`, `skills/`, `docker/`, `docs/specs/`. Nothing else is changed.
- `third_party/` is upstream's, with its own licences (`third_party/THIRD_PARTY_LICENSES.md`).
  This app does not enable the codecs or TrueType support that use it.

To update: copy a newer upstream tree over this folder with the same exclusions, record the new
commit here, rebuild and test on a Tab5.
