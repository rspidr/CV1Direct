#![windows_subsystem = "windows"]

use eframe::egui::{self, Color32};

struct Blank {
    background: egui::TextureHandle,
}

impl eframe::App for Blank {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        let rect = ctx.screen_rect();
        ctx.layer_painter(egui::LayerId::background()).image(
            self.background.id(),
            rect,
            egui::Rect::from_min_max(egui::pos2(0., 0.), egui::pos2(1., 1.)),
            Color32::WHITE,
        );
        egui::CentralPanel::default()
            .frame(egui::Frame::NONE)
            .show(ctx, |ui| {
                ui.allocate_ui_with_layout(
                    egui::vec2(ui.available_width(), 34.),
                    egui::Layout::right_to_left(egui::Align::Center),
                    |ui| {
                        let maximized = ctx.input(|i| i.viewport().maximized.unwrap_or(false));
                        for (index, command) in [
                            egui::ViewportCommand::Close,
                            egui::ViewportCommand::Maximized(!maximized),
                            egui::ViewportCommand::Minimized(true),
                        ]
                        .into_iter()
                        .enumerate()
                        {
                            let response = ui
                                .add_sized(
                                    [46., 34.],
                                    egui::Button::new("")
                                    .fill(Color32::from_rgba_unmultiplied(255, 255, 255, 18))
                                    .stroke(egui::Stroke::new(1_f32, Color32::from_white_alpha(70))),
                                );
                            let center = response.rect.center();
                            let icon_stroke = egui::Stroke::new(1.5_f32, Color32::WHITE);
                            match index {
                                0 => {
                                    ui.painter().line_segment(
                                        [egui::pos2(center.x - 7., center.y - 6.), egui::pos2(center.x + 7., center.y + 6.)],
                                        icon_stroke,
                                    );
                                    ui.painter().line_segment(
                                        [egui::pos2(center.x + 7., center.y - 6.), egui::pos2(center.x - 7., center.y + 6.)],
                                        icon_stroke,
                                    );
                                }
                                1 => {
                                    ui.painter().rect_stroke(
                                        egui::Rect::from_center_size(center, egui::vec2(12., 12.)),
                                        0.,
                                        icon_stroke,
                                        egui::StrokeKind::Inside,
                                    );
                                }
                                _ => {
                                    ui.painter().line_segment(
                                        [egui::pos2(center.x - 7., center.y + 5.), egui::pos2(center.x + 7., center.y + 5.)],
                                        icon_stroke,
                                    );
                                }
                            }
                            if response.clicked() {
                                ctx.send_viewport_cmd(command);
                            }
                        }
                    },
                );
                let drag_rect = egui::Rect::from_min_max(
                    ui.min_rect().min,
                    egui::pos2(ui.max_rect().right() - 138., ui.min_rect().top() + 34.),
                );
                if ui
                    .interact(
                        drag_rect,
                        ui.id().with("blank-window-drag"),
                        egui::Sense::drag(),
                    )
                    .drag_started()
                {
                    ctx.send_viewport_cmd(egui::ViewportCommand::StartDrag);
                }
            });
    }
}

fn main() -> eframe::Result<()> {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_icon(
                eframe::icon_data::from_png_bytes(include_bytes!(concat!(
                    env!("OUT_DIR"),
                    "/badge.png"
                )))
                .expect("generated badge PNG"),
            )
            .with_decorations(false)
            .with_inner_size([1140., 720.])
            .with_min_inner_size([960., 520.]),
        ..Default::default()
    };

    eframe::run_native(
        "CV1 Direct Blank",
        options,
        Box::new(|cc| {
            cc.egui_ctx.set_visuals(egui::Visuals::dark());
            let image = image::load_from_memory(include_bytes!("../../liquid_glass_blur.png"))
                .expect("bundled liquid-glass background must be a valid PNG")
                .to_rgba8();
            let size = [image.width() as usize, image.height() as usize];
            let color_image = egui::ColorImage::from_rgba_unmultiplied(size, image.as_raw());
            let background = cc.egui_ctx.load_texture(
                "liquid-glass-background",
                color_image,
                egui::TextureOptions::LINEAR,
            );
            Ok(Box::new(Blank { background }))
        }),
    )
}
