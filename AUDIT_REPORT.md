# CV1Direct audit report

## Fixed in this pass

- `cv1direct/rate.ps1` now validates the requested EDID timing before stopping SteamVR.
- The final SteamVR settings write now uses a unique temporary file and an atomic replacement, reducing the chance of corrupt JSON after a crash or power loss.
- If a preset fails, the script now attempts to remove the EDID override before restoring the 90 Hz profile.
- Internal child-script launches now use explicit `-File` arguments and `RemoteSigned` instead of interpolated `-Command` strings with `ExecutionPolicy Bypass`.
- FOV inputs now reject non-finite, non-positive, and extreme values.
- Temporary display-rate changes now validate refresh/height ranges and fail if Windows rejects the final apply call.
- SteamVR's pre-switch backup is refreshed on every switch instead of becoming stale.

## Remaining limitations

- The user menu exposes only predefined timing presets; users cannot enter custom pixel clocks, porches, row counts, or arbitrary timings. Rates above 120 Hz are labelled experimental, but they still use the app's supplied presets. The blank-screen risk described here applies to the developer-only custom timing experiments and malformed external edits, not normal preset selection. Applying any EDID override still requires administrator access.
- The release executable and scripts are not code-signed. Users should obtain the package from a trusted source and verify its hash before running it.
- The Rust release build has a lockfile, but dependencies should still be reviewed with `cargo audit` before publishing.
- If Windows or the display path leaves the headset unavailable before the script can run its failure handler, manual recovery may still be required.
- The project contains development tools, captures, old executables, and build output outside the standalone package. They should not be shipped to users.

## Verification boundary

This is a source/configuration audit. I did not apply a display timing, modify the registry, stop SteamVR, or claim that experimental rates are safe.
