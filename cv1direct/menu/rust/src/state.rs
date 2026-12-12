use crate::{installation::Installation, settings::Selection};
use serde_json::Value;
use std::{fs, io, path::Path};

pub fn read_json(path: &Path) -> io::Result<Value> {
    let bytes = fs::read(path)?;
    Ok(serde_json::from_slice(
        bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(&bytes),
    )?)
}

fn numeric(v: &Value) -> Option<f64> {
    v.as_f64()
        .or_else(|| v.as_str()?.parse().ok())
        .or_else(|| v.as_bool().map(|b| u8::from(b) as f64))
}

pub struct DriverState {
    pub active: bool,
    pub height_available: bool,
    pub values: Selection,
    pub display: DisplayInfo,
}

#[derive(Clone, Default)]
pub struct DisplayInfo {
    pub width: String,
    pub height: String,
    pub frame_lines: String,
    pub row_shift: String,
    pub distortion_points: usize,
}

impl DriverState {
    pub fn read(install: &Installation) -> io::Result<Self> {
        let vr = read_json(&install.settings)?;
        let defaults = read_json(
            &install
                .driver_dir
                .join("resources/settings/default.vrsettings"),
        )?;
        let section = format!("driver_{}", install.driver_name);
        let mut values = Selection::new();
        for key in OPTION_KEYS {
            let value = vr[&section].get(*key).unwrap_or(&defaults[&section][*key]);
            values.insert(
                key.to_string(),
                numeric(value).unwrap_or_default().to_string(),
            );
        }
        let skip = install.driver_dir.join("skip.txt");
        if skip.is_file() {
            let text = fs::read_to_string(skip)?;
            if let Some(value) = text.split_whitespace().next() {
                values.insert("hidden_area_percent".into(), value.to_owned());
            }
        }
        let table = fs::read_to_string(install.driver_dir.join("resources/distortion_table.txt"))?;
        let driver_section = vr.get(&section).or_else(|| defaults.get(&section));
        let display_section = vr
            .get("driver_cv1-bindings_display")
            .or_else(|| vr.get("driver_cv1direct_display"))
            .or_else(|| defaults.get("driver_cv1-bindings_display"));
        let display_field = |name: &str| {
            display_section
                .and_then(|s| s.get(name))
                .map(|v| v.to_string())
                .unwrap_or_else(|| "unknown".into())
        };
        let driver_field = |name: &str| {
            driver_section
                .and_then(|s| s.get(name))
                .map(|v| v.to_string())
                .unwrap_or_else(|| "unknown".into())
        };
        let distortion_points = table
            .lines()
            .skip(1)
            .filter(|l| !l.trim().is_empty())
            .count();
        let lens = table
            .lines()
            .nth(1)
            .unwrap_or("")
            .split_whitespace()
            .skip(2)
            .take(4)
            .collect::<Vec<_>>();
        if lens.len() != 4 {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "Incomplete left-eye lens table",
            ));
        }
        for (key, tangent) in FOV_KEYS.iter().zip(lens) {
            let t: f64 = tangent
                .parse()
                .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "Invalid lens angle"))?;
            values.insert(key.to_string(), format!("{:.1}", t.atan().to_degrees()));
        }
        values.insert(
            "refresh_rate".into(),
            numeric(&vr["steamvr"]["preferredRefreshRate"])
                .unwrap_or(90.0)
                .to_string(),
        );
        Ok(Self {
            active: vr["steamvr"]["forcedDriver"].as_str() == Some(install.driver_name.as_str()),
            height_available: vr[&section].get("height_add").is_some(),
            values,
            display: DisplayInfo {
                width: display_field("window_width"),
                height: display_field("window_height"),
                frame_lines: driver_field("frame_lines"),
                row_shift: driver_field("row_shift"),
                distortion_points,
            },
        })
    }
}

pub const FOV_KEYS: &[&str] = &["View up", "View down", "View outer", "View inner"];
pub const OPTION_KEYS: &[&str] = &[
    "hidden_area_percent",
    "lens_scale",
    "lens_shift_x",
    "lens_shift_y",
    "color_fringe",
    "trigger_full_at",
    "grip_full_at",
    "release_at",
    "steady_hands",
    "buzz_boost",
    "grip_pitch",
    "grip_forward",
    "predict_extra_ms",
    "oculus_predict_ms",
    "tracking_rescue",
];

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn imported_values_accept_all_existing_storage_types() {
        for value in [Value::from(1), Value::from("1.0"), Value::from(true)] {
            assert_eq!(numeric(&value), Some(1.0));
        }
    }
}
