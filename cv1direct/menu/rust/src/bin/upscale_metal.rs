fn main() -> Result<(), Box<dyn std::error::Error>> {
    let source = image::open("metal_background.png")?;
    let upscaled = source.resize_exact(3840, 2160, image::imageops::FilterType::Lanczos3);
    upscaled.save("metal_background.png")?;
    Ok(())
}
