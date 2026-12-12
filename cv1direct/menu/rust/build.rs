use image::{imageops, Rgba, RgbaImage};
use std::{env, fs, path::PathBuf, process::Command};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    println!("cargo:rerun-if-changed=../logo_neon.png");
    println!("cargo:rerun-if-changed=../logo.ico");
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let source = image::open("../logo_neon.png")?.into_luma_alpha8();
    let mark = imageops::resize(&source, 220, 220, imageops::FilterType::Lanczos3);
    let mut badge = RgbaImage::from_pixel(256, 256, Rgba([0, 0, 0, 0]));
    let mark = RgbaImage::from_fn(220, 220, |x, y| {
        let [gray, alpha] = mark.get_pixel(x, y).0;
        Rgba([gray, gray, gray, alpha])
    });
    imageops::overlay(&mut badge, &mark, 18, 18);
    for y in 224..229 {
        for x in 97..159 {
            badge.put_pixel(x, y, Rgba([210, 210, 210, 255]));
        }
    }
    badge.save(out.join("badge.png"))?;
    let original = image::open("../logo.ico")?.to_rgba8();
    let silver = RgbaImage::from_fn(original.width(), original.height(), |x, y| {
        let [r, g, b, a] = original.get_pixel(x, y).0;
        let gray = ((r as u16 * 54 + g as u16 * 183 + b as u16 * 19) / 256) as u8;
        let silver = gray.saturating_add(25);
        Rgba([silver, silver, silver, a])
    });
    silver.save(out.join("silver-headset-logo.png"))?;
    if env::var("CARGO_CFG_TARGET_OS")? == "windows" {
        fs::copy("../logo.ico", out.join("badge.ico"))?;
        fs::write(out.join("badge.rc"), "1 ICON \"badge.ico\"\n")?;
        let kit = PathBuf::from(
            env::var_os("ProgramFiles(x86)").unwrap_or_else(|| r"C:\Program Files (x86)".into()),
        )
        .join("Windows Kits/10/bin");
        let rc = fs::read_dir(kit)
            .into_iter()
            .flatten()
            .filter_map(Result::ok)
            .map(|entry| entry.path().join("x64/rc.exe"))
            .filter(|p| p.is_file())
            .max()
            .unwrap_or_else(|| PathBuf::from("rc.exe"));
        if !Command::new(rc)
            .current_dir(&out)
            .args(["/nologo", "/fo", "badge.res", "badge.rc"])
            .status()?
            .success()
        {
            return Err("Windows icon resource compilation failed".into());
        }
        println!(
            "cargo:rustc-link-arg-bin=cv1direct-menu={}",
            out.join("badge.res").display()
        );
    }
    Ok(())
}
