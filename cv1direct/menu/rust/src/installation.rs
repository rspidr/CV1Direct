use serde_json::Value;
use std::{
    fs, io,
    path::{Path, PathBuf},
};

pub struct Installation {
    pub settings: PathBuf,
    pub runtime_bin: PathBuf,
    pub driver_dir: PathBuf,
    pub scripts: PathBuf,
    pub driver_name: String,
}

fn paths<'a>(registry: &'a Value, key: &str) -> impl Iterator<Item = PathBuf> + 'a {
    registry
        .get(key)
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
        .filter_map(Value::as_str)
        .map(PathBuf::from)
}

impl Installation {
    pub fn discover(local_app_data: &Path, executable: &Path) -> io::Result<Self> {
        let bytes = fs::read(local_app_data.join("openvr/openvrpaths.vrpath"))?;
        let registry: Value =
            serde_json::from_slice(bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(&bytes))?;
        let first = |key: &str| {
            paths(&registry, key).next().ok_or_else(|| {
                io::Error::new(
                    io::ErrorKind::InvalidData,
                    format!("Missing OpenVR {key} path"),
                )
            })
        };
        let settings = first("config")?.join("steamvr.vrsettings");
        let runtime_bin = first("runtime")?.join("bin/win64");
        let here = executable.parent().ok_or_else(|| {
            io::Error::new(io::ErrorKind::InvalidInput, "Missing executable directory")
        })?;
        let bundled = here.join("cv1direct/driver");
        let registered = paths(&registry, "external_drivers").filter(|dir| {
            matches!(
                dir.file_name().and_then(|n| n.to_str()),
                Some("cv1-bindings" | "cv1direct")
            )
        });
        for driver_dir in [bundled.join("cv1-bindings"), bundled.join("cv1direct")]
            .into_iter()
            .chain(registered)
        {
            if !driver_dir
                .join("resources/settings/default.vrsettings")
                .is_file()
            {
                continue;
            }
            if let Some(scripts) = driver_dir.parent().and_then(Path::parent) {
                if scripts.join("switch.ps1").is_file() {
                    let driver_name = driver_dir
                        .file_name()
                        .unwrap()
                        .to_string_lossy()
                        .into_owned();
                    return Ok(Self {
                        scripts: scripts.to_owned(),
                        settings,
                        runtime_bin,
                        driver_dir,
                        driver_name,
                    });
                }
            }
        }
        Err(io::Error::new(
            io::ErrorKind::NotFound,
            "CV1 driver or control scripts not found",
        ))
    }
}
