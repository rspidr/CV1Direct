use cv1direct_menu::{
    installation::Installation,
    lens_tangents, rate_profile,
    settings::{update_driver_options, Selection},
    state::{read_json, FOV_KEYS, OPTION_KEYS},
};
use std::{
    fs, io,
    os::windows::process::CommandExt,
    process::{Command, Output},
    thread,
    time::{Duration, Instant},
};

fn command(program: &str) -> Command {
    let mut c = Command::new(program);
    c.creation_flags(0x08000000);
    c
}
fn checked(output: Output) -> io::Result<()> {
    if output.status.success() {
        Ok(())
    } else {
        Err(io::Error::other(
            format!(
                "{} {}",
                String::from_utf8_lossy(&output.stderr),
                String::from_utf8_lossy(&output.stdout)
            )
            .trim()
            .to_owned(),
        ))
    }
}
pub fn script(i: &Installation, name: &str, args: &[&str]) -> io::Result<()> {
    checked(
        command("powershell.exe")
            .args(["-NoProfile", "-ExecutionPolicy", "RemoteSigned", "-File"])
            .arg(i.scripts.join(name))
            .args(args)
            .output()?,
    )
}
fn running() -> io::Result<bool> {
    let o = command("tasklist.exe")
        .args(["/FI", "IMAGENAME eq vrserver.exe", "/FO", "CSV", "/NH"])
        .output()?;
    if !o.status.success() {
        checked(o)?;
        return Ok(false);
    }
    Ok(String::from_utf8_lossy(&o.stdout)
        .to_ascii_lowercase()
        .contains("\"vrserver.exe\""))
}
fn stop() -> io::Result<()> {
    for exe in [
        "vrmonitor.exe",
        "vrserver.exe",
        "vrcompositor.exe",
        "vrdashboard.exe",
        "vrwebhelper.exe",
        "vrstartup.exe",
    ] {
        command("taskkill.exe").args(["/F", "/IM", exe]).output()?;
    }
    let start = Instant::now();
    while running()? {
        if start.elapsed() > Duration::from_secs(15) {
            return Err(io::Error::other("SteamVR is still running"));
        }
        thread::sleep(Duration::from_millis(250));
    }
    Ok(())
}
fn start(i: &Installation) -> io::Result<()> {
    Command::new(i.runtime_bin.join("vrstartup.exe"))
        .spawn()
        .map(|_| ())
}
pub fn restart(i: &Installation) -> io::Result<()> {
    stop()?;
    start(i)
}
pub fn setup(i: &Installation) -> io::Result<()> {
    for path in [
        i.settings.clone(),
        i.runtime_bin.join("vrstartup.exe"),
        i.runtime_bin.join("vrpathreg.exe"),
        i.driver_dir.join("driver.vrdrivermanifest"),
        i.driver_dir
            .join(format!("bin/win64/driver_{}.dll", i.driver_name)),
        i.scripts.join("switch.ps1"),
    ] {
        if !path.is_file() {
            return Err(io::Error::other(format!(
                "Setup requires {}",
                path.display()
            )));
        }
    }
    script(i, "switch.ps1", &["-On"])?;
    if read_json(&i.settings)?["steamvr"]["forcedDriver"].as_str() != Some(&i.driver_name) {
        return Err(io::Error::other(
            "SteamVR did not save the CV1 Direct driver selection.",
        ));
    }
    let deadline = Instant::now() + Duration::from_secs(25);
    while Instant::now() < deadline {
        let output = command("tasklist.exe")
            .args(["/FI", "IMAGENAME eq vrcompositor.exe", "/FO", "CSV", "/NH"])
            .output()?;
        if output.status.success()
            && String::from_utf8_lossy(&output.stdout)
                .to_ascii_lowercase()
                .contains("\"vrcompositor.exe\"")
            && running()?
        {
            return Ok(());
        }
        thread::sleep(Duration::from_millis(500));
    }
    Err(io::Error::other("CV1 Direct is configured, but SteamVR did not finish starting. Check the Rift connection and Oculus runtime, then retry setup."))
}
pub fn apply(i: &Installation, values: &Selection, changes: &Selection) -> io::Result<()> {
    let rate = changes
        .get("refresh_rate")
        .map(|s| {
            s.parse()
                .ok()
                .and_then(rate_profile)
                .ok_or_else(|| io::Error::other("Unknown refresh rate"))
        })
        .transpose()?;
    let fov = FOV_KEYS.iter().any(|k| changes.contains_key(*k));
    let mut angles = [0.0; 4];
    for (j, key) in FOV_KEYS.iter().enumerate() {
        angles[j] = values
            .get(*key)
            .and_then(|s| s.parse::<f64>().ok())
            .ok_or_else(|| io::Error::other("Invalid view angle"))?;
    }
    let options: Selection = changes
        .iter()
        .filter(|(k, _)| OPTION_KEYS.contains(&k.as_str()))
        .map(|(k, v)| (k.clone(), v.clone()))
        .collect();
    if !fov && rate.is_none() && changes.keys().all(|k| k == "hidden_area_percent") {
        if let Some(skip) = changes.get("hidden_area_percent") {
            fs::write(i.driver_dir.join("skip.txt"), format!("{skip}\r\n"))?;
        }
        return Ok(());
    }
    let was_running = running()?;
    let old_table = if fov {
        Some(fs::read(
            i.driver_dir.join("resources/distortion_table.txt"),
        )?)
    } else {
        None
    };
    if was_running {
        stop()?;
    }
    let result = (|| {
        if let Some(skip) = changes.get("hidden_area_percent") {
            fs::write(i.driver_dir.join("skip.txt"), format!("{skip}\r\n"))?;
        }
        if !options.is_empty() {
            let mut vr = read_json(&i.settings)?;
            update_driver_options(&mut vr, &i.driver_name, &options)?;
            let tmp = i
                .settings
                .with_extension(format!("{}.tmp", std::process::id()));
            fs::write(&tmp, serde_json::to_vec_pretty(&vr)?)?;
            fs::rename(&tmp, &i.settings)?;
        }
        // Only a FOV change rebuilds the lens map. A refresh-only change must
        // leave an existing table alone instead of overwriting an externally
        // edited FOV with stale values cached by the menu.
        if fov {
            let t = lens_tangents(angles);
            script(
                i,
                "widen.ps1",
                &[
                    "-Up", &t[0], "-Down", &t[1], "-Outer", &t[2], "-Inner", &t[3],
                ],
            )?;
        }
        if let Some((args, _)) = rate {
            script(i, "rate.ps1", &args.split_whitespace().collect::<Vec<_>>())?;
        }
        Ok(())
    })();
    if result.is_err() {
        if let Some(bytes) = old_table {
            let table = i.driver_dir.join("resources/distortion_table.txt");
            let tmp = table.with_extension(format!("{}.rollback.tmp", std::process::id()));
            let _ = fs::write(&tmp, bytes).and_then(|_| fs::rename(&tmp, &table));
        }
    }
    if was_running && (rate.is_none() || result.is_err()) {
        let restart_result = running().and_then(|is_running| {
            if is_running { Ok(()) } else { start(i) }
        });
        if let Err(restart_error) = restart_result {
            return match result {
                Ok(()) => Err(restart_error),
                Err(apply_error) => Err(io::Error::other(format!(
                    "Apply failed: {apply_error}. SteamVR recovery also failed: {restart_error}"
                ))),
            };
        }
    }
    result
}
