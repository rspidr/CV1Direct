#![windows_subsystem = "windows"]

use eframe::egui::{self, Color32};

fn draw_background(ctx: &egui::Context, texture: &egui::TextureHandle) {
    let rect = ctx.screen_rect();
    let image_aspect = 16.0 / 9.0;
    let view_aspect = rect.width() / rect.height().max(1.0);
    let (u0, v0, u1, v1) = if view_aspect < image_aspect {
        let visible_u = view_aspect / image_aspect;
        ((1.0 - visible_u) * 0.5, 0.0, 1.0 - (1.0 - visible_u) * 0.5, 1.0)
    } else {
        let visible_v = image_aspect / view_aspect;
        (0.0, (1.0 - visible_v) * 0.5, 1.0, 1.0 - (1.0 - visible_v) * 0.5)
    };
    ctx.layer_painter(egui::LayerId::background()).image(
        texture.id(),
        rect,
        egui::Rect::from_min_max(egui::pos2(u0, v0), egui::pos2(u1, v1)),
        Color32::WHITE,
    );
}

struct Preview {
    background: egui::TextureHandle,
}

impl eframe::App for Preview {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        draw_background(ctx, &self.background);
        ctx.request_repaint();
    }
}

fn main() -> eframe::Result<()> {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_decorations(false)
            .with_inner_size([1140., 720.])
            .with_min_inner_size([960., 520.]),
        ..Default::default()
    };
    eframe::run_native(
        "CV1 Background Preview",
        options,
        Box::new(|cc| {
            let image = image::load_from_memory(include_bytes!("../../metal_background.png"))
                .expect("embedded metal background")
                .to_rgba8();
            let background = cc.egui_ctx.load_texture(
                "metal background preview",
                egui::ColorImage::from_rgba_unmultiplied(
                    [image.width() as usize, image.height() as usize],
                    image.as_raw(),
                ),
                egui::TextureOptions::LINEAR,
            );
            Ok(Box::new(Preview { background }))
        }),
    )
}
