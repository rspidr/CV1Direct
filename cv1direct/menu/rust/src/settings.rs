use serde_json::Value;
use std::collections::BTreeMap;
use std::fs::{self, File, OpenOptions};
use std::io::{self, BufReader, Write};
use std::path::{Path, PathBuf};

pub type Selection = BTreeMap<String, String>;

pub enum Snapshot {
    Draft,
    Previous,
}

impl Snapshot {
    fn filename(&self) -> &'static str {
        match self {
            Self::Draft => "draft.json",
            Self::Previous => "previous.json",
        }
    }
}

/// Uses the same per-user files as the Windows Forms app.
pub struct SelectionStore(PathBuf);

impl SelectionStore {
    pub fn new(local_app_data: &Path, driver: &str) -> io::Result<Self> {
        if !matches!(driver, "cv1-bindings" | "cv1direct") {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "Unknown CV1 driver",
            ));
        }
        Ok(Self(local_app_data.join("CV1 Direct").join(driver)))
    }

    pub fn load(&self, snapshot: Snapshot) -> io::Result<Option<Selection>> {
        let file = match File::open(self.0.join(snapshot.filename())) {
            Ok(file) => file,
            Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(None),
            Err(e) => return Err(e),
        };
        // .NET Framework may include a UTF-8 byte-order mark.
        let mut reader = BufReader::new(file);
        use std::io::Read;
        let mut bytes = Vec::new();
        reader.read_to_end(&mut bytes)?;
        serde_json::from_slice(bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(&bytes))
            .map(Some)
            .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))
    }

    pub fn save(&self, snapshot: Snapshot, values: &Selection) -> io::Result<()> {
        fs::create_dir_all(&self.0)?;
        let dest = self.0.join(snapshot.filename());
        let mut serial = 0u32;
        let (temp, mut file) = loop {
            let temp = dest.with_extension(format!("{}.{}.tmp", std::process::id(), serial));
            match OpenOptions::new().write(true).create_new(true).open(&temp) {
                Ok(file) => break (temp, file),
                Err(e) if e.kind() == io::ErrorKind::AlreadyExists => serial += 1,
                Err(e) => return Err(e),
            }
        };
        let result = (|| {
            file.write_all(&serde_json::to_vec(values)?)?;
            file.sync_all()?;
            drop(file);
            fs::rename(&temp, dest)
        })();
        if result.is_err() {
            let _ = fs::remove_file(temp);
        }
        result
    }
}

/// Merge only the driver's own options, preserving SteamVR and other drivers.
pub fn update_driver_options(
    vr: &mut Value,
    driver: &str,
    selection: &Selection,
) -> io::Result<()> {
    let invalid = || {
        io::Error::new(
            io::ErrorKind::InvalidData,
            "Invalid SteamVR settings object",
        )
    };
    let root = vr.as_object_mut().ok_or_else(invalid)?;
    let section = root
        .entry(format!("driver_{driver}"))
        .or_insert_with(|| serde_json::json!({}));
    let options = section.as_object_mut().ok_or_else(invalid)?;
    for (key, value) in selection {
        let stored = if key == "tracking_rescue" {
            Value::Bool(value == "1")
        } else {
            Value::String(value.clone())
        };
        options.insert(key.clone(), stored);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn merging_keeps_unrelated_settings_and_boolean_type() {
        let mut vr = serde_json::json!({"steamvr":{"forcedDriver":"cv1-bindings"}, "driver_cv1-bindings":{"other":7}});
        let updates = Selection::from([("tracking_rescue".into(), "1".into())]);
        update_driver_options(&mut vr, "cv1-bindings", &updates).unwrap();
        assert_eq!(vr["driver_cv1-bindings"]["other"], 7);
        assert_eq!(vr["driver_cv1-bindings"]["tracking_rescue"], true);
        assert_eq!(vr["steamvr"]["forcedDriver"], "cv1-bindings");
    }
}
