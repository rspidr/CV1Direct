# Frontend collaboration

Repository: https://github.com/rspidr/CV1Direct

Canonical application source: `cv1direct/menu/rust/`.
Start with `Cargo.toml` and `src/`. Check the configured binary before editing;
this workspace contains preview binaries as well as the application.

Build from that folder with `cargo build --release --locked`.
Rust is needed to build, not to run the distributed application.

Make UI changes on a separate branch and submit a pull request. Keep display
timing scripts, driver C++ code, setting ranges, and Apply/Reset behavior intact
unless the change explicitly calls for them. Building the UI does not require
applying headset settings.

The standalone and menu-package folders are distribution copies, excluded from
Git. Do not edit those copies as frontend source. Build outputs, ZIP archives,
logs, and local backup folders are also excluded. Existing files remain on disk.

Current headset experiments are not release-certified. Preserve the saved timing
profiles under `timing/profiles/`; visual recovery must be confirmed through the
headset rather than inferred from a successful mode log.
