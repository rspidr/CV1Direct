use image::{Rgba, RgbaImage};

fn clamp(v: f32) -> u8 {
    v.clamp(0.0, 255.0) as u8
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let (width, height) = (2048_u32, 1280_u32);
    let mut image = RgbaImage::new(width, height);

    for y in 0..height {
        for x in 0..width {
            let u = x as f32 / (width - 1) as f32;
            let v = y as f32 / (height - 1) as f32;

            let t = ((u - 0.5) * -0.819 + (v - 0.5) * 0.574 + 0.55).clamp(0.0, 1.0);
            let stops = [
                (0.00, [23.0, 25.0, 26.0]),
                (0.25, [85.0, 89.0, 90.0]),
                (0.48, [32.0, 35.0, 36.0]),
                (0.68, [119.0, 121.0, 121.0]),
                (1.00, [23.0, 25.0, 26.0]),
            ];
            let mut a = stops[0].1;
            let mut b = stops[1].1;
            let mut local = 0.0;
            for pair in stops.windows(2) {
                if t >= pair[0].0 && t <= pair[1].0 {
                    a = pair[0].1;
                    b = pair[1].1;
                    local = (t - pair[0].0) / (pair[1].0 - pair[0].0);
                    break;
                }
            }
            let mut r = a[0] + (b[0] - a[0]) * local;
            let mut g = a[1] + (b[1] - a[1]) * local;
            let mut bl = a[2] + (b[2] - a[2]) * local;

            let radial = (-3.2
                * (((u - 0.5) / 0.78).powi(2) + ((v - 0.45) / 0.68).powi(2)))
                .exp()
                * 0.25;
            r += 255.0 * radial;
            g += 255.0 * radial;
            bl += 255.0 * radial;

            let curves = [
                (0.18 + 0.22 * u + 0.10 * (3.0 * u).sin(), 0.020, 38.0, 1.0),
                (0.47 - 0.30 * u + 0.08 * (3.6 * u + 0.8).sin(), 0.026, 30.0, 0.82),
                (0.79 + 0.16 * u + 0.06 * (4.2 * u).sin(), 0.030, 24.0, 0.70),
            ];
            for (curve, width, strength, weight) in curves {
                let d = v - curve;
                let highlight = (-(d / width).powi(2)).exp() * strength * weight;
                let shadow = (-((d + width * 2.2) / (width * 1.8)).powi(2)).exp()
                    * strength
                    * 0.55
                    * weight;
                r += highlight - shadow;
                g += highlight - shadow;
                bl += highlight - shadow;
            }

            let brushed = 2.2 * (u * 850.0 + v * 210.0).sin();
            let fine = 0.9 * (u * 2917.0 + v * 1543.0).sin();
            r += brushed + fine;
            g += brushed + fine;
            bl += brushed + fine;
            image.put_pixel(x, y, Rgba([clamp(r), clamp(g), clamp(bl), 255]));
        }
    }

    image.save("metal_background.png")?;
    Ok(())
}
