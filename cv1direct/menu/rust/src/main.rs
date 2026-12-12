#![windows_subsystem = "windows"]
mod actions;
mod controls;
use cv1direct_menu::{
    installation::Installation,
    profiles::ProfileStore,
    rate_profile,
    settings::{Selection, SelectionStore, Snapshot},
    state::{read_json, DriverState, FOV_KEYS, OPTION_KEYS},
    FOV_PRESETS,
};
use eframe::egui::{self, Color32, RichText};
const PAGES: [&str; 7] = [
    "Rift CV1",
    "Touch controllers",
    "Tracking sensors",
    "Setup",
    "Diagnostics",
    "Logs",
    "Profiles",
];
const BG: Color32 = Color32::from_rgb(42, 42, 42);
const PANEL: Color32 = Color32::from_rgba_premultiplied(40, 40, 40, 212);
const LINE: Color32 = Color32::from_rgba_premultiplied(138, 138, 138, 150);
const TEXT: Color32 = Color32::from_rgb(248, 248, 248);
const MUTED: Color32 = Color32::from_rgb(215, 215, 215);
const GOOD: Color32 = Color32::from_rgb(179, 211, 187);
const BAD: Color32 = Color32::from_rgb(238, 156, 156);

fn metal_background(ctx: &egui::Context) -> egui::TextureHandle {
    let bytes = include_bytes!("../liquid_glass.png");
    let image = image::load_from_memory(bytes)
        .expect("bundled metal background must be a valid PNG")
        .to_rgba8();
    let size = [image.width() as usize, image.height() as usize];
    let color_image = egui::ColorImage::from_rgba_unmultiplied(size, image.as_raw());
    ctx.load_texture("metal-background", color_image, egui::TextureOptions::LINEAR)
}

fn headset_logo(ctx: &egui::Context) -> egui::TextureHandle {
    let bytes = include_bytes!(concat!(env!("OUT_DIR"), "/silver-headset-logo.png"));
    let image = image::load_from_memory(bytes)
        .expect("bundled headset logo must be a valid PNG")
        .to_rgba8();
    let size = [image.width() as usize, image.height() as usize];
    let color_image = egui::ColorImage::from_rgba_unmultiplied(size, image.as_raw());
    ctx.load_texture("original-headset-logo", color_image, egui::TextureOptions::LINEAR)
}

use std::{
    env, fs, io,
    path::PathBuf,
    sync::{mpsc, Arc},
    time::Duration,
};

struct Menu {
    background: egui::TextureHandle,
    headset_logo: egui::TextureHandle,
    device: usize,
    install: Arc<Installation>,
    store: SelectionStore,
    saved: DriverState,
    values: Selection,
    rate_touched: bool,
    reset: bool,
    status: String,
    activity_log: Vec<String>,
    work: Option<mpsc::Receiver<io::Result<()>>>,
    applying: bool,
    baseline: i32,
    profile: i32,
    skip_rec: Option<i32>,
    profiles: ProfileStore,
    profile_name: String,
    profile_names: Vec<String>,
    delete_profile: Option<String>,
}
impl Menu {
    fn locations() -> io::Result<(Installation, PathBuf)> {
        let local = PathBuf::from(
            env::var_os("LOCALAPPDATA")
                .ok_or_else(|| io::Error::other("Local AppData unavailable"))?,
        );
        let local = if local.join("openvr/openvrpaths.vrpath").is_file() {
            local
        } else {
            env::var_os("USERPROFILE")
                .map(PathBuf::from)
                .map(|p| p.join("AppData/Local"))
                .filter(|p| p.join("openvr/openvrpaths.vrpath").is_file())
                .unwrap_or(local)
        };
        Ok((Installation::discover(&local, &env::current_exe()?)?, local))
    }
    fn new(ctx: &egui::Context) -> io::Result<Self> {
        let (i, local) = Self::locations()?;
        let background = metal_background(ctx);
        let headset_logo = headset_logo(ctx);
        let store = SelectionStore::new(&local, &i.driver_name)?;
        let profiles = ProfileStore::new(&local, &i.driver_name)?;
        let profile_names = profiles.names().unwrap_or_default();
        let saved = DriverState::read(&i)?;
        let mut values = saved.values.clone();
        let draft = store.load(Snapshot::Draft)?.unwrap_or_default();
        let rate_touched = draft.contains_key("refresh_rate");
        stage(&mut values, draft);
        let h = fs::read_to_string(i.driver_dir.join("real_height.txt")).unwrap_or_default();
        let mut h = h.split_whitespace().filter_map(|s| s.parse::<i32>().ok());
        let baseline = h.next().unwrap_or(69).clamp(60, 84);
        let profile = h.next().unwrap_or_else(|| {
            fs::read_to_string(i.driver_dir.join("height.txt"))
                .ok()
                .and_then(|s| s.trim().parse::<f64>().ok())
                .filter(|x| x.abs() > 0.001)
                .map(|x| baseline + (x / 0.0254).round() as i32)
                .unwrap_or(0)
        });
        let skip_rec = recommend(&i, &saved.values);
        let menu = Self {
            background,
            headset_logo,
            device: if saved.active { 0 } else { 3 },
            install: Arc::new(i),
            store,
            saved,
            values,
            rate_touched,
            reset: false,
            status: String::new(),
            activity_log: vec!["Ready. No operation is running.".into()],
            work: None,
            applying: false,
            baseline,
            profile,
            skip_rec,
            profiles,
            profile_name: profile_names
                .first()
                .cloned()
                .unwrap_or_else(|| "default".into()),
            profile_names,
            delete_profile: None,
        };
        Ok(menu)
    }
    fn changes(&self) -> Selection {
        self.values
            .iter()
            .filter(|(k, v)| {
                self.saved.values.get(*k) != Some(*v)
                    || (self.rate_touched && k.as_str() == "refresh_rate")
            })
            .map(|(k, v)| (k.clone(), v.clone()))
            .collect()
    }
    fn selected_option(&self, key: &str) -> &str {
        let Some(value) = self.values.get(key).and_then(|v| v.parse::<f64>().ok()) else {
            return "—";
        };
        let Some((numbers, labels)) = controls::choices(key) else {
            return "—";
        };
        numbers.iter().position(|n| (*n - value).abs() < 0.0001)
            .map(|index| labels[index])
            .unwrap_or("Custom")
    }
    fn launch(
        &mut self,
        msg: &str,
        job: impl FnOnce(&Installation) -> io::Result<()> + Send + 'static,
    ) {
        if self.work.is_some() {
            return;
        }
        let i = self.install.clone();
        let (tx, rx) = mpsc::channel();
        std::thread::spawn(move || {
            let _ = tx.send(job(&i));
        });
        self.status = msg.into();
        self.log(format!("START: {}", msg));
        self.work = Some(rx);
    }
    fn log(&mut self, message: impl Into<String>) {
        self.activity_log.push(message.into());
        if self.activity_log.len() > 100 {
            let remove = self.activity_log.len() - 100;
            self.activity_log.drain(0..remove);
        }
    }
    fn recovery(error: &str) -> &'static str {
        let e = error.to_ascii_lowercase();
        if e.contains("invalidoutputdesktop") || e.contains("headset is on desktop") {
            "Fix: close SteamVR, unplug the Rift HDMI/USB, restart Windows, reconnect the Rift, start Oculus/ReLinked VR, then apply 90 Hz first."
        } else if e.contains("administrator") || e.contains("access") || e.contains("uac") {
            "Fix: approve the administrator prompt, then press Apply again."
        } else if e.contains("steamvr") || e.contains("vrserver") || e.contains("compositor") {
            "Fix: close SteamVR completely, reconnect the Rift, then press Restart SteamVR."
        } else if e.contains("override") || e.contains("display") || e.contains("mode") {
            "Fix: reconnect the Rift and apply 90 Hz before trying another preset."
        } else if e.contains("setup") || e.contains("not found") {
            "Fix: run Setup, confirm SteamVR and Oculus are installed, then retry."
        } else {
            "Fix: read the detailed error, correct the stated problem, and retry."
        }
    }
    fn toggle(&mut self, on: bool) {
        if !on
            && self.saved.values["refresh_rate"]
                .parse::<f64>()
                .unwrap_or(90.)
                > 90.
        {
            self.status = "Apply 90 Hz before turning the driver off.".into();
            return;
        }
        self.launch("Switching driver…", move |i| {
            actions::script(i, "switch.ps1", &[if on { "-On" } else { "-Off" }])
        });
    }
    fn apply(&mut self) {
        if let Err(e) = self.store.save(Snapshot::Previous, &self.saved.values) {
            self.status = e.to_string();
            return;
        }
        let changes = self.changes();
        let values = self.values.clone();
        self.applying = true;
        self.launch("Applying settings…", move |i| {
            actions::apply(i, &values, &changes)
        });
    }
    fn save_profile(&mut self) {
        match self.profiles.save(&self.profile_name, &self.values) {
            Ok(()) => {
                self.profile_names = self.profiles.names().unwrap_or_default();
                self.status = format!("Profile '{}' saved.", self.profile_name);
            }
            Err(e) => self.status = e.to_string(),
        }
    }
    fn load_profile(&mut self) {
        match self.profiles.load(&self.profile_name) {
            Ok(Some(v)) => {
                stage(&mut self.values, v);
                self.rate_touched = true;
                self.status = format!("Profile '{}' loaded.", self.profile_name);
            }
            Ok(None) => self.status = "Profile not found.".into(),
            Err(e) => self.status = e.to_string(),
        }
    }
    fn poll(&mut self) {
        let Some(rx) = &self.work else { return };
        let result = match rx.try_recv() {
            Ok(r) => r,
            Err(mpsc::TryRecvError::Empty) => return,
            Err(e) => Err(io::Error::other(e)),
        };
        let pending = self.changes();
        let rate_failed = self.applying
            && pending.contains_key("refresh_rate")
            && result.is_err();
        let original_error = result.as_ref().err().map(ToString::to_string);
        self.work = None;
        match &result {
            Ok(()) => self.log("DONE: operation completed successfully"),
            Err(e) => {
                self.log(format!("ERROR: {e}"));
                self.log(format!("ACTION: {}", Self::recovery(&e.to_string())));
            }
        }
        match DriverState::read(&self.install) {
            Ok(s) => {
                self.values = s.values.clone();
                self.saved = s;
                if self.applying && result.is_ok() {
                    self.rate_touched = false;
                } else {
                    stage(&mut self.values, pending);
                }
                self.skip_rec = recommend(&self.install, &self.saved.values);
            }
            Err(e) => {
                self.status = e.to_string();
                self.log(format!("ERROR: could not reload settings: {e}"));
                self.log(format!("ACTION: {}", Self::recovery(&e.to_string())));
                self.applying = false;
                return;
            }
        }
        if rate_failed
            && self
                .values
                .get("refresh_rate")
                .and_then(|v| v.parse::<u16>().ok())
                .unwrap_or(90)
                > 90
        {
            let recovery_status = format!(
                "Apply failed: {}. Attempting safe 90 Hz recovery.",
                original_error.unwrap_or_default()
            );
            self.applying = false;
            self.rate_touched = false;
            self.launch("Applying safe 90 Hz recovery.", |i| {
                actions::script(i, "rate.ps1", &["-Hz", "90"])
            });
            self.status = recovery_status;
            self.log("ACTION: safe 90 Hz recovery started");
            return;
        }
        self.status = match result {
            Ok(()) => {
                if self.applying {
                    "Settings applied.".into()
                } else {
                    "SteamVR operation complete.".into()
                }
            }
            Err(e) => e.to_string(),
        };
        self.applying = false;
        if let Err(e) = self.store.save(Snapshot::Draft, &self.changes()) {
            self.status = e.to_string();
        }
    }
    fn defaults(&mut self) -> io::Result<()> {
        let all = read_json(
            &self
                .install
                .driver_dir
                .join("resources/settings/default.vrsettings"),
        )?;
        let data = &all[format!("driver_{}", self.install.driver_name)];
        let mut values = Selection::new();
        for key in OPTION_KEYS {
            if let Some(v) = data.get(key) {
                values.insert(
                    key.to_string(),
                    match v.as_bool() {
                        Some(b) => u8::from(b).to_string(),
                        None => v
                            .as_str()
                            .map(str::to_owned)
                            .unwrap_or_else(|| v.to_string()),
                    },
                );
            }
        }
        values.insert("refresh_rate".into(), "90".into());
        stage(&mut self.values, values);
        self.preset(0);
        Ok(())
    }
    fn preset(&mut self, n: usize) {
        for (k, v) in FOV_KEYS.iter().zip(FOV_PRESETS[n]) {
            self.values.insert(k.to_string(), v.to_string());
        }
    }
    fn card(&mut self, ui: &mut egui::Ui, title: &str, rows: &[(&str, &str)]) {
        let headset = self.device == 0;
        let device_card = self.device <= 2;
        let compact = device_card && ui.ctx().screen_rect().height()
            < if headset { 710. } else { 760. };
        egui::Frame::group(ui.style())
            .fill(if device_card { Color32::from_black_alpha(206) } else { PANEL })
            .stroke((1_f32, LINE))
            .corner_radius(13)
            .inner_margin(egui::Margin::symmetric(16, if compact { 9 } else { 16 }))
            .show(ui, |ui| {
                ui.set_min_width(ui.available_width());
                if headset && matches!(title, "Display" | "Lens calibration") {
                    // Keep the two top cards aligned even when the recommendation is hidden.
                    ui.set_min_height(if compact { 164. } else { 178. });
                }
                if compact {
                    ui.spacing_mut().item_spacing.y = 4.;
                }
                ui.horizontal(|ui| {
                    let icon = match title {
                        "Display" => "",
                        "Field of view" => "↔",
                        "Lens calibration" => "◎",
                        "Touch inputs" => "⊞",
                        "Stability & haptics" => "≈",
                        "Hand position" => "↔",
                        "Tracking" => "⊙",
                        _ => "↕",
                    };
                    egui::Frame::NONE
                        .fill(Color32::from_rgba_unmultiplied(245, 245, 242, 48))
                        .stroke((1., Color32::from_rgba_unmultiplied(255, 255, 255, 145)))
                        .corner_radius(8)
                        .inner_margin(5)
                        .show(ui, |ui| {
                            if title == "Display" {
                                let (rect, _) = ui.allocate_exact_size(egui::vec2(18., 18.), egui::Sense::hover());
                                let screen = egui::Rect::from_min_size(rect.min + egui::vec2(2., 2.), egui::vec2(14., 10.));
                                ui.painter().rect_stroke(screen, 1., (1.2, TEXT), egui::StrokeKind::Inside);
                                ui.painter().line_segment(
                                    [egui::pos2(rect.center().x, screen.bottom()), egui::pos2(rect.center().x, rect.bottom() - 2.)],
                                    (1.2, TEXT),
                                );
                                ui.painter().line_segment(
                                    [egui::pos2(rect.center().x - 4., rect.bottom() - 2.), egui::pos2(rect.center().x + 4., rect.bottom() - 2.)],
                                    (1.2, TEXT),
                                );
                            } else {
                                ui.label(RichText::new(icon).color(TEXT).size(14.));
                            }
                        });
                    ui.label(
                        RichText::new(title)
                            .size(18.)
                            .strong()
                            .color(TEXT),
                    );
                });
                ui.separator();
                for &(key, label) in rows {
                    if key == "View up" {
                        let selected = FOV_PRESETS.iter().position(|preset| {
                            FOV_KEYS.iter().zip(preset).all(|(key, value)| {
                                self.values[*key].parse::<f64>().ok() == Some(f64::from(*value))
                            })
                        });
                        if let Some(index) = controls::segments(
                            ui, "FOV", None, &["Normal", "Medium", "Wide", "Tall", "Max"], selected,
                        ) {
                            self.preset(index);
                        }
                    }
                    let touched = controls::row(ui, &mut self.values, key, label);
                    if key == "refresh_rate" {
                        self.rate_touched |= touched;
                        if let Some((_, hint)) =
                            self.values[key].parse().ok().and_then(rate_profile)
                        {
                            ui.label(RichText::new(hint).color(MUTED));
                        }
                    }
                    if key == "hidden_area_percent" {
                        if let Some(n) = self.skip_rec.filter(|_| {
                            FOV_KEYS
                                .iter()
                                .all(|k| self.values[*k] == self.saved.values[*k])
                        }) {
                            ui.horizontal(|ui| {
                                let recommendation = RichText::new(format!("Recommended: {n}%")).color(MUTED);
                                if ui.add(egui::Button::new(recommendation).frame(false))
                                    .on_hover_text("Use the recommended Skip edges setting")
                                    .clicked()
                                {
                                    self.values.insert(key.into(), n.to_string());
                                }
                            });
                        }
                    }
                }
            });
        ui.add_space(9.);
    }
    fn wide_fov_card(&mut self, ui: &mut egui::Ui) {
        let compact = ui.ctx().screen_rect().height() < 710.;
        egui::Frame::group(ui.style())
            .fill(Color32::from_black_alpha(206))
            .stroke((1_f32, LINE))
            .corner_radius(13)
            .inner_margin(egui::Margin::symmetric(16, if compact { 9 } else { 16 }))
            .show(ui, |ui| {
                ui.set_min_width(ui.available_width());
                ui.horizontal(|ui| {
                    egui::Frame::NONE
                        .fill(Color32::from_rgba_unmultiplied(245, 245, 242, 48))
                        .stroke((1., Color32::from_rgba_unmultiplied(255, 255, 255, 145)))
                        .corner_radius(8)
                        .inner_margin(5)
                        .show(ui, |ui| { ui.label(RichText::new("↔").color(TEXT).size(14.)); });
                    ui.label(RichText::new("Field of view").size(18.).strong().color(TEXT));
                });
                ui.separator();
                let selected = FOV_PRESETS.iter().position(|preset| {
                    FOV_KEYS.iter().zip(preset).all(|(key, value)| {
                        self.values[*key].parse::<f64>().ok() == Some(f64::from(*value))
                    })
                });
                if let Some(index) = controls::segments(
                    ui, "FOV", None, &["Normal", "Medium", "Wide", "Tall", "Max"], selected,
                ) {
                    self.preset(index);
                }
                ui.add_space(if compact { 4. } else { 10. });
                ui.columns(2, |columns| {
                    for (key, label) in [("View up", "View up"), ("View down", "View down")] {
                        controls::row(&mut columns[0], &mut self.values, key, label);
                    }
                    for (key, label) in [("View outer", "View outer"), ("View inner", "View inner")] {
                        controls::row(&mut columns[1], &mut self.values, key, label);
                    }
                });
            });
        ui.add_space(9.);
    }
    fn height(&mut self, ui: &mut egui::Ui) {
        if !self.saved.height_available {
            return;
        }
        egui::Frame::group(ui.style())
            .fill(Color32::from_black_alpha(206))
            .stroke((1., LINE))
            .corner_radius(12)
            .inner_margin(14)
            .show(ui, |ui| {
                ui.strong("Height & floor");
                let b = ui
                    .add(
                        egui::Slider::new(&mut self.baseline, 60..=84)
                            .text("Baseline")
                            .custom_formatter(feet),
                    )
                    .on_hover_text("Your real height without shoes.")
                    .changed();
                let mut p = if self.profile == 0 { 59 } else { self.profile };
                let changed = ui
                    .add(
                        egui::Slider::new(&mut p, 59..=84)
                            .text("Profile")
                            .custom_formatter(feet),
                    )
                    .on_hover_text("Your height in games. Off uses your real height.")
                    .changed();
                if b || changed {
                    self.profile = if p == 59 { 0 } else { p };
                    let add = if self.profile == 0 {
                        0.
                    } else {
                        (self.profile - self.baseline) as f64 * 0.0254
                    };
                    let result = fs::write(
                        self.install.driver_dir.join("height.txt"),
                        format!("{add:.4}\r\n"),
                    )
                    .and_then(|_| {
                        fs::write(
                            self.install.driver_dir.join("real_height.txt"),
                            format!("{} {}\r\n", self.baseline, self.profile),
                        )
                    });
                    if let Err(e) = result {
                        self.status = e.to_string();
                    }
                }
                if ui
                    .button("Calibrate floor")
                    .on_hover_text("Place the right controller flat on the floor.")
                    .clicked()
                {
                    self.status =
                        match fs::write(self.install.driver_dir.join("calibrate.txt"), "1\r\n") {
                            Ok(()) => "Keep the right controller still on the floor.".into(),
                            Err(e) => e.to_string(),
                        };
                }
            });
    }
    fn tools_page(&mut self, ui: &mut egui::Ui) {
        let d = self.saved.display.clone();
        ui.vertical(|ui| {
            ui.add_space(4.);
            if self.device == 4 {
            let refresh = self.saved.values.get("refresh_rate").map(String::as_str).unwrap_or("unknown");
            ui.label(format!("Configured refresh rate: {refresh} Hz"));
            ui.label(if self.saved.active { "CV1 Direct is active." } else { "Stock Oculus mode is active." });
            ui.horizontal_wrapped(|ui| {
                ui.label(format!("Driver: {}", self.install.driver_name));
                ui.label(format!("Display: {} × {}", d.width, d.height));
                ui.label(format!("Frame lines: {}", d.frame_lines));
                ui.label(format!("Row shift: {}", d.row_shift));
                ui.label(format!("Lens table: {} points", d.distortion_points));
            });
            if ui.button("Copy diagnostics to clipboard").clicked() {
                let report = format!("CV1 Direct\nDriver: {}\nActive: {}\nConfigured display: {}x{}\nFrame lines: {}\nRow shift: {}\nLens points: {}\nConfigured refresh: {} Hz", self.install.driver_name, self.saved.active, d.width, d.height, d.frame_lines, d.row_shift, d.distortion_points, refresh);
                ui.ctx().copy_text(report);
                self.status = "Diagnostics copied.".into();
            }
            } else if self.device == 3 {
            ui.label("Connect your Rift and start the Oculus runtime. Setup enables CV1 Direct and restarts SteamVR.");
            if ui.button("Set up CV1 Direct").clicked() {
                self.launch("Setting up CV1 Direct...", actions::setup);
            }
            if !self.status.is_empty() {
                ui.label(&self.status);
            }
            for (label, ok) in [
                ("SteamVR configuration found", self.install.settings.is_file()),
                ("SteamVR runtime found", self.install.runtime_bin.join("vrstartup.exe").is_file()),
                ("CV1 driver manifest found", self.install.driver_dir.join("driver.vrdrivermanifest").is_file()),
                ("Control scripts found", self.install.scripts.join("switch.ps1").is_file()),
            ] { ui.colored_label(if ok { GOOD } else { BAD }, format!("{} {}", if ok { "✓" } else { "!" }, label)); }
            } else if self.device == 6 {
            ui.label("Save the selected settings under a name. Load stages them for review, then Apply settings activates them.");
            ui.horizontal(|ui| {
                ui.text_edit_singleline(&mut self.profile_name);
                if ui.button("Save current").clicked() { self.save_profile(); }
                if ui.button("Load").clicked() { self.load_profile(); }
                if ui
                    .add_enabled(
                        self.profile_names.contains(&self.profile_name),
                        egui::Button::new("Delete profile"),
                    )
                    .clicked()
                {
                    self.delete_profile = Some(self.profile_name.clone());
                }
            });
            ui.horizontal_wrapped(|ui| { for n in self.profile_names.clone() { if ui.selectable_label(self.profile_name == n, n.clone()).clicked() { self.profile_name = n; } } });
            }
        });
    }
    fn logs_page(&mut self, ui: &mut egui::Ui) {
        let available_height = ui.available_height();
        egui::Frame::NONE.inner_margin(egui::Margin::symmetric(20, 0)).show(ui, |ui| {
            egui::Frame::group(ui.style())
                .fill(Color32::from_black_alpha(206))
                .stroke((1., LINE))
                .corner_radius(13)
                .inner_margin(egui::Margin::symmetric(16, 14))
                .show(ui, |ui| {
                    ui.set_width((ui.available_width() - 32.).max(0.));
                    ui.set_min_height((available_height - 12.).max(200.) - 28.);
                    ui.horizontal(|ui| {
                        ui.label(RichText::new("Session activity").size(18.).strong().color(TEXT));
                        ui.label(RichText::new(format!("{} entries", self.activity_log.len())).color(MUTED));
                        ui.add_space((ui.available_width() - 80.).max(0.));
                        if ui.button("Clear log").clicked() {
                            self.activity_log.clear();
                            self.log("Log cleared.");
                        }
                    });
                    ui.label(RichText::new("Errors include their recommended fix directly below the message.").color(MUTED));
                    ui.separator();
                    ui.horizontal(|ui| {
                        ui.add_sized([44., 21.], egui::Label::new(RichText::new("#").strong().color(MUTED)));
                        ui.add_sized([72., 21.], egui::Label::new(RichText::new("TYPE").strong().color(MUTED)));
                        ui.label(RichText::new("MESSAGE / RECOMMENDED FIX").strong().color(MUTED));
                    });
                    ui.separator();
                    let log_height = (available_height - 115.).max(85.);
                    egui::ScrollArea::vertical()
                        .max_height(log_height)
                        .stick_to_bottom(true)
                        .show(ui, |ui| {
                            let mut index = 0;
                            while index < self.activity_log.len() {
                                let line = &self.activity_log[index];
                                let (kind, message) = line.split_once(':').unwrap_or(("INFO", line.as_str()));
                                let kind = match kind { "ERROR" | "ACTION" | "DONE" | "START" => kind, _ => "INFO" };
                                let fix = if kind == "ERROR" {
                                    self.activity_log.get(index + 1)
                                        .and_then(|next| next.strip_prefix("ACTION:"))
                                } else { None };
                                egui::Frame::NONE
                                    .fill(if index % 2 == 0 { Color32::from_black_alpha(70) } else { Color32::TRANSPARENT })
                                    .inner_margin(egui::Margin::symmetric(5, 7))
                                    .show(ui, |ui| {
                                        ui.set_width(ui.available_width());
                                        ui.horizontal_top(|ui| {
                                            ui.add_sized([44., 23.], egui::Label::new(format!("{}", index + 1)));
                                            ui.add_sized([72., 23.], egui::Label::new(RichText::new(kind).strong().color(if kind == "ERROR" { BAD } else { MUTED })));
                                            ui.vertical(|ui| {
                                                ui.set_max_width((ui.available_width() - 8.).max(80.));
                                                ui.label(RichText::new(message.trim()).color(TEXT));
                                                if let Some(action) = fix {
                                                    ui.add_space(4.);
                                                    ui.label(RichText::new(format!("Recommended fix: {}", action.trim().trim_start_matches("Fix:").trim())).color(MUTED));
                                                }
                                            });
                                        });
                                    });
                                index += if fix.is_some() { 2 } else { 1 };
                            }
                        });
                });
        });
    }
}
fn feet(v: f64, _: std::ops::RangeInclusive<usize>) -> String {
    let n = v as i32;
    if n < 60 {
        "Off".into()
    } else {
        format!("{}′ {}″", n / 12, n % 12)
    }
}
fn stage(current: &mut Selection, incoming: Selection) {
    for (k, s) in incoming {
        let Ok(v) = s.parse::<f64>() else { continue };
        if !v.is_finite() || !current.contains_key(&k) {
            continue;
        }
        let value = if let Some((ns, _)) = controls::choices(&k) {
            ns.iter()
                .copied()
                .min_by(|a, b| (a - v).abs().total_cmp(&(b - v).abs()))
                .unwrap()
        } else {
            let (lo, hi, step) = controls::range(&k);
            (lo + (((v - lo as f64) / step as f64).round() as i32).saturating_mul(step))
                .clamp(lo, hi) as f64
        };
        current.insert(k, value.to_string());
    }
}
fn recommend(i: &Installation, v: &Selection) -> Option<i32> {
    let text = fs::read_to_string(i.driver_dir.join("never_lit.txt")).ok()?;
    let nums: Vec<f64> = text
        .split_whitespace()
        .filter_map(|s| s.parse().ok())
        .collect();
    if nums.len() < 5 {
        return None;
    }
    for (j, k) in FOV_KEYS.iter().enumerate() {
        if (v[*k].parse::<f64>().ok()?.to_radians().tan() - nums[j + 1]).abs() > 0.02 {
            return None;
        }
    }
    Some((nums[0] as i32).clamp(1, 99))
}
// One high-resolution raster surface; all panels are drawn above it.
fn custom_background(ctx: &egui::Context, background: Option<&egui::TextureHandle>) {
    let rect = ctx.screen_rect();
    let p = ctx.layer_painter(egui::LayerId::background());
    p.rect_filled(rect, 0, BG);
    if let Some(background) = background {
        p.image(
            background.id(),
            rect,
            egui::Rect::from_min_max(egui::pos2(0., 0.), egui::pos2(1., 1.)),
            Color32::from_rgba_unmultiplied(255, 255, 255, 255),
        );
    }
    p.rect_filled(rect, 0, Color32::from_rgba_unmultiplied(12, 12, 12, 86));
    if background.is_some() {
        // Combine the 35% wallpaper shade and the former strip tint (176/255).
        // Apply their combined opacity uniformly underneath the UI.
        const WALLPAPER_SHADE_ALPHA: u8 = 204;
        p.with_clip_rect(rect)
            .rect_filled(rect, 0, Color32::from_black_alpha(WALLPAPER_SHADE_ALPHA));
    }
}

fn polished_window_rim(ctx: &egui::Context) {
    let painter = ctx.layer_painter(egui::LayerId::new(
        egui::Order::Foreground,
        egui::Id::new("polished-window-rim"),
    ));
    // Keep the antialiased corner strokes entirely inside the viewport.
    let edge = ctx.screen_rect().shrink(1.25);
    painter.rect_stroke(
        edge,
        7.,
        (2., Color32::from_gray(188)),
        egui::StrokeKind::Inside,
    );
    painter.rect_stroke(
        edge.shrink(2.),
        5.,
        (0.8, Color32::from_gray(238)),
        egui::StrokeKind::Inside,
    );
    painter.rect_stroke(
        edge.shrink(4.),
        3.,
        (1., Color32::from_gray(24)),
        egui::StrokeKind::Inside,
    );
}
struct App(Result<Menu, String>);
impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        let background = self.0.as_ref().ok().map(|menu| &menu.background);
        custom_background(ctx, background);
        let menu = match &mut self.0 {
            Ok(m) => m,
            Err(e) => {
                ctx.send_viewport_cmd(egui::ViewportCommand::Title("CV1 Direct — Setup".into()));
                egui::CentralPanel::default().show(ctx, |ui| {
                    ui.heading("CV1 Direct setup assistant");
                    ui.label("The control panel could not find a ready SteamVR installation.");
                    ui.separator();
                    ui.colored_label(Color32::from_rgb(240, 120, 100), e.as_str());
                    ui.add_space(8.);
                    ui.label("Complete these steps, then start CV1 Direct again:");
                    for step in [
                        "1. Install SteamVR and launch it once so OpenVR creates its paths.",
                        "2. Install and configure the Oculus/Meta PC software and confirm the Rift is detected.",
                        "3. Start ReLinked VR (or your Oculus runtime) before enabling CV1 Direct.",
                        "4. Keep this folder intact so the bundled driver and control scripts stay together.",
                    ] { ui.label(step); }
                    ui.add_space(10.);
                    ui.label("Compatibility checks performed on the normal startup path include the SteamVR settings file, runtime executable, driver manifest, and control scripts.");
                });
                return;
            }
        };
        menu.poll();
        let busy = menu.work.is_some();
        if busy {
            ctx.request_repaint_after(Duration::from_millis(150));
            if ctx.input(|i| i.viewport().close_requested()) {
                ctx.send_viewport_cmd(egui::ViewportCommand::CancelClose);
            }
        }
        egui::TopBottomPanel::top("header")
            .exact_height(70.)
            .frame(egui::Frame::NONE)
            .show(ctx, |ui| {
                let bounds = ui.max_rect();
                let drag_bounds = egui::Rect::from_min_max(
                    bounds.min,
                    egui::pos2(bounds.right() - 135., bounds.bottom()),
                );
                if ui
                    .interact(
                        drag_bounds,
                        ui.id().with("window-drag"),
                        egui::Sense::drag(),
                    )
                    .drag_started()
                {
                    ctx.send_viewport_cmd(egui::ViewportCommand::StartDrag);
                }
                let painter = ui.painter();
                painter.line_segment(
                    [bounds.left_bottom(), bounds.right_bottom()],
                    (1.0_f32, LINE),
                );
                let logo_frame = egui::Rect::from_min_size(
                    egui::pos2(bounds.left() + 17., bounds.top() + 7.),
                    egui::vec2(56., 56.),
                );
                painter.rect_filled(logo_frame, 9., Color32::from_black_alpha(225));
                painter.rect_stroke(
                    logo_frame,
                    9.,
                    (1.5, Color32::from_gray(226)),
                    egui::StrokeKind::Inside,
                );
                painter.image(
                    menu.headset_logo.id(),
                    logo_frame.shrink(4.),
                    egui::Rect::from_min_max(egui::pos2(0.10, 0.10), egui::pos2(0.90, 0.90)),
                    Color32::WHITE,
                );
                painter.text(
                    egui::pos2(bounds.left() + 91., bounds.center().y),
                    egui::Align2::LEFT_CENTER,
                    "CV1 Direct",
                    egui::FontId::proportional(30.),
                    TEXT,
                );

                let maximized = ctx.input(|i| i.viewport().maximized.unwrap_or(false));
                for (index, (glyph, tip, command)) in [
                    ("−", "Minimize", egui::ViewportCommand::Minimized(true)),
                    (
                        if maximized { "❐" } else { "□" },
                        if maximized { "Restore" } else { "Maximize" },
                        egui::ViewportCommand::Maximized(!maximized),
                    ),
                    ("×", "Close", egui::ViewportCommand::Close),
                ]
                .into_iter()
                .enumerate()
                {
                    let rect = egui::Rect::from_min_size(
                        egui::pos2(
                            bounds.right() - 126. + index as f32 * 39.,
                            bounds.center().y - 14.5,
                        ),
                        egui::vec2(36., 29.),
                    );
                    if ui
                        .put(
                            rect,
                            egui::Button::new(RichText::new(glyph).size(17.)).frame(false),
                        )
                        .on_hover_text(tip)
                        .clicked()
                    {
                        ctx.send_viewport_cmd(command);
                    }
                }
            });
        egui::TopBottomPanel::top("dashboard-navigation")
            .show_separator_line(false)
            .frame(egui::Frame::NONE.inner_margin(egui::Margin::symmetric(22, 6)))
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    for (page, title) in [(0, "Headset"), (1, "Controllers"), (2, "Tracking"), (6, "Profiles")] {
                        let selected = menu.device == page;
                        let label = RichText::new(title).color(if selected { Color32::from_gray(24) } else { TEXT });
                        if ui.add(egui::Button::new(label).selected(selected).min_size(egui::vec2(90., 30.))).clicked() {
                            menu.device = page;
                        }
                    }
                    ui.separator();
                    ui.menu_button("Tools", |ui| {
                        for page in [4, 5] {
                            if ui.selectable_label(menu.device == page, PAGES[page]).clicked() {
                                menu.device = page;
                                ui.close_menu();
                            }
                        }
                        ui.separator();
                        if ui.add_enabled(!busy, egui::Button::new("Restart SteamVR")).clicked() {
                            menu.launch("Restarting SteamVR…", actions::restart);
                            ui.close_menu();
                        }
                        if ui.add_enabled(!busy, egui::Button::new("Restore previous settings")).clicked() {
                            match menu.store.load(Snapshot::Previous) {
                                Ok(Some(values)) => {
                                    stage(&mut menu.values, values);
                                    menu.rate_touched = false;
                                    menu.status = "Previous settings selected.".into();
                                }
                                Ok(None) => menu.status = "No previous settings saved.".into(),
                                Err(error) => menu.status = error.to_string(),
                            }
                            ui.close_menu();
                        }
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let selected = menu.device == 3;
                        let label = RichText::new("Setup").color(if selected { Color32::from_gray(24) } else { TEXT });
                        if ui.add(egui::Button::new(label).selected(selected).min_size(egui::vec2(76., 30.))).clicked() {
                            menu.device = 3;
                        }
                        let active = menu.saved.active;
                        ui.add_enabled_ui(!busy, |ui| {
                            ui.menu_button(if active { "Driver active" } else { "Driver off" }, |ui| {
                                for (on, title) in [(true, "Active"), (false, "Off")] {
                                    if ui.selectable_label(active == on, title).clicked() {
                                        if active != on {
                                            menu.toggle(on);
                                        }
                                        ui.close_menu();
                                    }
                                }
                            });
                        });
                        if let Some(rate) = menu.saved.values.get("refresh_rate") {
                            ui.label(RichText::new(format!("{rate} Hz configured")).color(MUTED));
                        }
                    });
                });
            });
        egui::TopBottomPanel::bottom("footer")
            .exact_height(if menu.device <= 2 {
                if ctx.screen_rect().height() < 710. { 92. } else { 112. }
            } else { 62. })
            .frame(egui::Frame::NONE.inner_margin(egui::Margin::symmetric(18, 0)))
            .show(ctx, |ui| {
                if menu.device <= 2 {
                    let compact = ctx.screen_rect().height() < 710.;
                    let pending = !menu.changes().is_empty();
                    let summary = match menu.device {
                        0 => {
                            let rate = menu.values.get("refresh_rate").map(String::as_str).unwrap_or("—");
                            let fov = FOV_PRESETS.iter().position(|preset| {
                                FOV_KEYS.iter().zip(preset).all(|(key, value)| {
                                    menu.values.get(*key).and_then(|v| v.parse::<f64>().ok()) == Some(f64::from(*value))
                                })
                            }).map(|n| ["Normal", "Medium", "Wide", "Tall", "Max"][n]).unwrap_or("Custom");
                            let skip = menu.values.get("hidden_area_percent").map(String::as_str).unwrap_or("—");
                            let colour = menu.selected_option("color_fringe");
                            format!("{rate} Hz   •   FOV {fov}   •   Skip edges {skip}%   •   Colour fix {colour}")
                        }
                        1 => format!("Trigger {}   •   Grip {}   •   Steady hands {}   •   Vibration {}",
                            menu.selected_option("trigger_full_at"), menu.selected_option("grip_full_at"),
                            menu.selected_option("steady_hands"), menu.selected_option("buzz_boost")),
                        _ => format!("Look-ahead {}   •   Oculus prediction {}   •   Tracking smoothing {}",
                            menu.selected_option("predict_extra_ms"), menu.selected_option("oculus_predict_ms"),
                            menu.selected_option("tracking_rescue")),
                    };
                    let status = menu.status.clone();
                    ui.add_space(7.);
                    egui::Frame::group(ui.style())
                        .fill(Color32::from_black_alpha(220))
                        .stroke((1., LINE))
                        .corner_radius(11)
                        .inner_margin(egui::Margin::symmetric(15, if compact { 7 } else { 12 }))
                        .show(ui, |ui| {
                            ui.set_min_width(ui.available_width());
                            ui.horizontal(|ui| {
                                let info_width = (ui.available_width() - 306.).max(0.);
                                ui.allocate_ui_with_layout(
                                    egui::vec2(info_width, if compact { 59. } else { 71. }),
                                    egui::Layout::top_down(egui::Align::Min),
                                    |ui| {
                                        let heading = if !status.is_empty() {
                                            status.as_str()
                                        } else if pending { "Unsaved changes" } else { "Settings up to date" };
                                        ui.add(egui::Label::new(RichText::new(heading).strong().color(TEXT)).truncate())
                                            .on_hover_text(heading);
                                        ui.label(RichText::new("SELECTED SETTINGS").size(10.).color(MUTED));
                                        ui.add(egui::Label::new(summary.as_str())
                                            .truncate())
                                            .on_hover_text(summary.as_str());
                                    },
                                );
                                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                                    if ui.add_enabled(!busy && pending,
                                        egui::Button::new(RichText::new("Apply settings").strong().color(Color32::from_gray(24)))
                                            .min_size(egui::vec2(139., 39.)).fill(Color32::from_gray(226)))
                                        .clicked() { menu.apply(); }
                                    if ui.add_enabled(!busy,
                                        egui::Button::new("Reset to defaults")
                                            .min_size(egui::vec2(143., 39.)).fill(Color32::from_gray(34)))
                                        .clicked() { menu.reset = true; }
                                });
                            });
                        });
                    return;
                }
                ui.add_space(6.);
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let pending = !menu.changes().is_empty();
                    if ui
                        .add_enabled(
                            !busy && pending,
                            egui::Button::new(
                                RichText::new("Apply settings").strong().color(Color32::from_gray(24)),
                            )
                            .min_size(egui::vec2(112., 30.))
                            .fill(Color32::from_gray(226)),
                        )
                        .clicked()
                    {
                        menu.apply();
                    }
                    if ui
                        .add_enabled(
                            !busy,
                            egui::Button::new("Reset to defaults")
                                .min_size(egui::vec2(128., 30.))
                                .fill(Color32::from_gray(34))
                        )
                        .clicked()
                    {
                        menu.reset = true
                    }
                    ui.with_layout(egui::Layout::left_to_right(egui::Align::Center), |ui| {
                        if pending {
                            ui.strong("Unsaved changes");
                        }
                        let status = if !menu.status.is_empty() {
                            menu.status.as_str()
                        } else if pending {
                            ""
                        } else {
                            "Settings up to date"
                        };
                        if !status.is_empty() {
                            ui.add(egui::Label::new(status).truncate())
                                .on_hover_text(status);
                        }
                    });
                });
            });
        egui::CentralPanel::default()
            .frame(egui::Frame::NONE)
            .show(ctx, |ui| {
            ui.add_enabled_ui(!busy, |ui| {
                let compact = menu.device <= 2 && ctx.screen_rect().height() < 710.;
                ui.add_space(if compact { 6. } else { 15. });
                ui.horizontal(|ui| {
                    ui.add_space(22.);
                    ui.label(RichText::new(PAGES[menu.device]).size(29.).strong().color(TEXT));
                });
                ui.add_space(if compact { 6. } else { 10. });
                if menu.device == 5 {
                    menu.logs_page(ui);
                    return;
                }
                egui::ScrollArea::vertical().auto_shrink([false, false]).show(ui, |ui| {
                    let device = menu.device;
                    let available = ui.available_width();
                    let width = if device == 0 {
                        (available - 40.).max(0.)
                    } else {
                        (available - 28.).clamp(0., 1120.)
                    };
                    ui.horizontal_top(|ui| {
                        ui.spacing_mut().item_spacing.x = 0.;
                        ui.add_space((available - width) / 2.);
                        ui.vertical(|ui| {
                            ui.set_width(width);
                            ui.spacing_mut().item_spacing.x = 5.;
                            if device >= 3 {
                                menu.tools_page(ui);
                            }
                            if device == 0 {
                                ui.spacing_mut().item_spacing.x = 16.;
                                ui.columns(2, |columns| {
                                    menu.card(
                                        &mut columns[0],
                                        "Display",
                                        &[("refresh_rate", "Refresh rate"), ("hidden_area_percent", "Skip edges")],
                                    );
                                    menu.card(
                                        &mut columns[1],
                                        "Lens calibration",
                                        &[
                                            ("lens_scale", "Lens scale"),
                                            ("lens_shift_x", "Lens left/right"),
                                            ("lens_shift_y", "Lens up/down"),
                                            ("color_fringe", "Colour fix"),
                                        ],
                                    );
                                });
                                menu.wide_fov_card(ui);
                            }
                            if device == 1 {
                                menu.card(
                                    ui,
                                    "Touch inputs",
                                    &[
                                        ("trigger_full_at", "Trigger strength"),
                                        ("grip_full_at", "Grip strength"),
                                        ("release_at", "Early throw"),
                                    ],
                                );
                                if compact {
                                    ui.columns(2, |columns| {
                                        menu.card(
                                            &mut columns[0],
                                            "Stability & haptics",
                                            &[
                                                ("steady_hands", "Steady hands"),
                                                ("buzz_boost", "Vibration"),
                                            ],
                                        );
                                        menu.card(
                                            &mut columns[1],
                                            "Hand position",
                                            &[
                                                ("grip_pitch", "Grip angle"),
                                                ("grip_forward", "Grip forward"),
                                            ],
                                        );
                                    });
                                } else {
                                    menu.card(ui, "Stability & haptics", &[
                                        ("steady_hands", "Steady hands"),
                                        ("buzz_boost", "Vibration"),
                                    ]);
                                    menu.card(ui, "Hand position", &[
                                        ("grip_pitch", "Grip angle"),
                                        ("grip_forward", "Grip forward"),
                                    ]);
                                }
                            }
                            if device == 2 {
                                menu.card(
                                    ui,
                                    "Tracking",
                                    &[
                                        ("predict_extra_ms", "Look-ahead"),
                                        ("oculus_predict_ms", "Oculus prediction"),
                                        ("tracking_rescue", "Tracking smoothing"),
                                    ],
                                );
                                menu.height(ui);
                            }
                        });
                    });
                });
            });
        });
        if let Some(name) = menu.delete_profile.clone() {
            egui::Modal::new("delete-profile".into()).show(ctx, |ui| {
                ui.heading("Delete saved profile?");
                ui.label(&name);
                ui.horizontal(|ui| {
                    if ui.button("Cancel").clicked() {
                        menu.delete_profile = None;
                    }
                    if ui.button("Delete profile").clicked() {
                        match menu.profiles.delete(&name) {
                            Ok(()) => {
                                menu.profile_names.retain(|saved| saved != &name);
                                menu.profile_name =
                                    menu.profile_names.first().cloned().unwrap_or_default();
                                menu.status = format!("Profile '{name}' deleted.");
                            }
                            Err(error) => {
                                menu.status = format!("Could not delete '{name}': {error}")
                            }
                        }
                        menu.delete_profile = None;
                    }
                });
            });
        }
        if menu.reset {
            egui::Modal::new("reset-confirm".into()).show(ctx, |ui| {
                ui.heading("Reset to Default?");
                ui.label("Select the default settings for review before applying them.");
                ui.horizontal(|ui| {
                    if ui.button("Cancel").clicked() {
                        menu.reset = false;
                    }
                    if ui.button("Select defaults").clicked() {
                        menu.status = match menu.defaults() {
                            Ok(()) => "Defaults selected.".into(),
                            Err(e) => e.to_string(),
                        };
                        menu.reset = false;
                    }
                });
            });
        }
        polished_window_rim(ctx);
    }
    fn on_exit(&mut self, _: Option<&eframe::glow::Context>) {
        if let Ok(m) = &self.0 {
            if let Err(e) = m.store.save(Snapshot::Draft, &m.changes()) {
                eprintln!("Could not save draft: {e}");
            }
        }
    }
}
fn main() -> eframe::Result<()> {
    if env::args().nth(1).as_deref() == Some("--check-settings") {
        let result = Menu::locations().and_then(|(i, _)| DriverState::read(&i));
        if let Err(e) = result {
            eprintln!("Settings check failed: {e}");
            std::process::exit(1)
        }
        return Ok(());
    }
    let options = eframe::NativeOptions {
        centered: true,
        viewport: egui::ViewportBuilder::default()
            .with_icon(
                eframe::icon_data::from_png_bytes(include_bytes!(concat!(
                    env!("OUT_DIR"),
                    "/original-logo.png"
                )))
                .expect("generated badge PNG"),
            )
            .with_decorations(false)
            .with_inner_size([1160., 740.])
            .with_min_inner_size([1040., 650.]),
        ..Default::default()
    };
    eframe::run_native(
        "CV1 Direct",
        options,
        Box::new(|cc| {
            cc.egui_ctx.set_theme(egui::Theme::Dark);
            let dir = PathBuf::from(env::var_os("WINDIR").unwrap_or_else(|| "C:\\Windows".into()))
                .join("Fonts");
            let mut fonts = egui::FontDefinitions::empty();
            for name in ["segoeui.ttf", "arial.ttf", "seguisym.ttf", "consola.ttf"] {
                if let Ok(bytes) = fs::read(dir.join(name)) {
                    fonts
                        .font_data
                        .insert(name.into(), egui::FontData::from_owned(bytes).into());
                    for family in [egui::FontFamily::Proportional, egui::FontFamily::Monospace] {
                        let list = fonts.families.entry(family.clone()).or_default();
                        if family == egui::FontFamily::Monospace && name == "consola.ttf" {
                            list.insert(0, name.into());
                        } else {
                            list.push(name.into());
                        }
                    }
                }
            }
            if fonts.font_data.is_empty() {
                return Err(io::Error::other("No supported Windows UI fonts found").into());
            }
            cc.egui_ctx.set_fonts(fonts);
            let mut style = (*cc.egui_ctx.style()).clone();
            let v = &mut style.visuals;
            *v = egui::Visuals::dark();
            let gray = Color32::from_gray;
            v.panel_fill = Color32::from_rgb(52, 52, 52);
            v.window_fill = Color32::from_rgb(54, 54, 54);
            v.extreme_bg_color = Color32::from_rgb(25, 25, 25);
            v.faint_bg_color = Color32::from_rgb(86, 86, 86);
            v.hyperlink_color = TEXT;
            v.selection.bg_fill = Color32::from_rgb(205, 205, 202);
            v.selection.stroke = egui::Stroke::new(1.0_f32, TEXT);
            v.slider_trailing_fill = true;
            for (widget, fill, text) in [
                (&mut v.widgets.noninteractive, 62, 230),
                (&mut v.widgets.inactive, 52, 240),
                (&mut v.widgets.hovered, 112, 248),
                (&mut v.widgets.active, 168, 250),
                (&mut v.widgets.open, 112, 248),
            ] {
                widget.bg_fill = gray(fill);
                widget.weak_bg_fill = gray(fill);
                widget.bg_stroke = egui::Stroke::new(1.0_f32, Color32::from_rgba_unmultiplied(255, 255, 255, 125));
                widget.fg_stroke = egui::Stroke::new(1.3_f32, gray(text));
                widget.corner_radius = 8.into();
            }
            style.spacing.item_spacing = egui::vec2(5., 7.);
            style.spacing.interact_size.y = 25.;
            style
                .text_styles
                .insert(egui::TextStyle::Body, egui::FontId::proportional(12.5));
            style
                .text_styles
                .insert(egui::TextStyle::Button, egui::FontId::proportional(11.5));
            cc.egui_ctx.set_style(style);
            Ok(Box::new(App(
                Menu::new(&cc.egui_ctx).map_err(|e| e.to_string()),
            )))
        }),
    )
}

#[cfg(test)]
mod integration {
    use super::*;
    #[test]
    fn skip_edges_apply_and_snapshots_round_trip_without_steamvr() -> io::Result<()> {
        let temp = env::temp_dir().join(format!("cv1-menu-test-{}", std::process::id()));
        fs::create_dir_all(&temp)?;
        let store = SelectionStore::new(&temp, "cv1-bindings")?;
        let i = Installation {
            settings: temp.join("unused"),
            runtime_bin: temp.clone(),
            driver_dir: temp.clone(),
            scripts: temp.clone(),
            driver_name: "cv1-bindings".into(),
        };
        let mut selections = Selection::new();
        for (k, v) in FOV_KEYS.iter().zip(FOV_PRESETS[0]) {
            selections.insert(k.to_string(), v.to_string());
        }
        let changed = Selection::from([("hidden_area_percent".into(), "41".into())]);
        actions::apply(&i, &selections, &changed)?;
        assert_eq!(fs::read_to_string(temp.join("skip.txt"))?.trim(), "41");
        store.save(Snapshot::Draft, &changed)?;
        assert_eq!(store.load(Snapshot::Draft)?, Some(changed.clone()));
        store.save(Snapshot::Draft, &Selection::new())?;
        assert_eq!(store.load(Snapshot::Draft)?, Some(Selection::new()));
        store.save(Snapshot::Previous, &changed)?;
        assert_eq!(store.load(Snapshot::Previous)?, Some(changed));
        fs::remove_dir_all(temp)
    }
}
