<!-- Keep the diff focused; preserve unrelated changes. -->

## Summary

<!-- What changed and why. Link issues or discussions (`Fixes #NNN`) when applicable. -->

## Validation

<!-- What observable behavior did you check? Include focused commands/results and any unobserved platform or hardware gaps. -->

```text
<!-- Windows: cmake --preset vs2026 && cmake --build --preset vs2026-debug && ctest --preset vs2026-debug -->
<!-- Linux:   cmake -S . -B build-linux -G Ninja && cmake --build build-linux && ctest --test-dir build-linux --output-on-failure -->
```

## Checklist

- [ ] Focused diff with no unrelated files, build output, or local scratch artifacts
- [ ] Requested behavior and nearest failure/recovery path are tested; `tools/check_format.py` passes (when C++/Python changed)
- [ ] Non-negotiable guarantees respected (passive input, no anti-cheat bypass/elevation, no extra network/telemetry, monotonic timing, profile/bundle compatibility)
- [ ] Affected documentation, `tools/test-gates.json`, and platform claims are accurate

<details>
<summary>Editor UI checklist (only when changing <code>layere</code>)</summary>

- [ ] Followed affected rules in `docs/DesignSystem.md` (theme/role tokens, native fonts, shared metrics; no local colors or rounded chrome)
- [ ] Checked keyboard focus, tab/button order, System/contrast themes, and screen-reader semantics
- [ ] `python tools/tests/test_design_system.py` and `python tools/check_design_system.py` pass, with focused native tests
- [ ] Attached rendered screenshots and noted unobserved Windows/Linux or hardware gaps
- [ ] Used disposable profiles and restored temporary settings

</details>
