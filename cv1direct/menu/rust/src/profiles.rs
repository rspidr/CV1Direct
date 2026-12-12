use crate::settings::Selection;
use std::{
    fs, io,
    path::{Path, PathBuf},
};

pub struct ProfileStore {
    dir: PathBuf,
}

impl ProfileStore {
    pub fn new(local_app_data: &Path, driver: &str) -> io::Result<Self> {
        let dir = local_app_data
            .join("CV1 Direct")
            .join(driver)
            .join("profiles");
        fs::create_dir_all(&dir)?;
        Ok(Self { dir })
    }
    fn path(&self, name: &str) -> PathBuf {
        let safe: String = name
            .chars()
            .filter(|c| c.is_ascii_alphanumeric() || *c == '-' || *c == '_')
            .take(48)
            .collect();
        self.dir.join(if safe.is_empty() {
            "profile.json".into()
        } else {
            format!("{safe}.json")
        })
    }
    pub fn names(&self) -> io::Result<Vec<String>> {
        let mut out = Vec::new();
        for e in fs::read_dir(&self.dir)? {
            let p = e?.path();
            if p.extension().and_then(|x| x.to_str()) == Some("json") {
                if let Some(s) = p.file_stem().and_then(|x| x.to_str()) {
                    out.push(s.to_owned());
                }
            }
        }
        out.sort();
        Ok(out)
    }
    pub fn load(&self, name: &str) -> io::Result<Option<Selection>> {
        match fs::read(self.path(name)) {
            Ok(b) => serde_json::from_slice(&b)
                .map(Some)
                .map_err(io::Error::other),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(None),
            Err(e) => Err(e),
        }
    }
    pub fn save(&self, name: &str, values: &Selection) -> io::Result<()> {
        fs::write(
            self.path(name),
            serde_json::to_vec_pretty(values).map_err(io::Error::other)?,
        )
    }
    pub fn delete(&self, name: &str) -> io::Result<()> {
        if name.is_empty()
            || name.len() > 48
            || !name
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
        {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "Invalid profile name",
            ));
        }
        fs::remove_file(self.path(name))
    }
}
