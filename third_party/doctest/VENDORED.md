# Vendored: doctest

- **Version:** v2.5.3 (released 2026-07-06)
- **Source:** https://github.com/doctest/doctest (tag `v2.5.3`)
- **File:** `doctest.h`
- **SHA256:** `cfd518a3ef90f67e1f3ba514df23fb3627437de1a2feeba78cf5062a40021421`
- **License:** MIT (see `LICENSE.txt`)
- **Vendored:** 2026-12-05

Header-only. `tests/CMakeLists.txt` exposes it as a `SYSTEM` include so doctest's
own warnings stay outside the project's `/W4 /WX` gate. Nothing is fetched at
configure or build time, so builds are hermetic offline.

To update: download the new tagged `doctest/doctest.h`, record its SHA256 here,
and rerun `scripts\cmake-vs.cmd --workflow --preset release`.
