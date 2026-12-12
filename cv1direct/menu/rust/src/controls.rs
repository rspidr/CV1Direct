pub fn tip(key: &str) -> &str {
    match key {
        "hidden_area_percent" => "Tells the game not to draw the parts the lenses hide, so it runs faster. Up to the recommended amount (shown below the slider) you lose nothing you can see. Higher starts cutting into the edge of your view. Auto picks for your graphics card. Changes apply live; restart the game to see them.",
        "lens_scale" => "Stops the world wobbling when you turn your head. Stare at something and turn left and right: if it slides the same way you turn, go up 1%; if it slides the other way, go down 1%. Apply restarts SteamVR.",
        "lens_shift_x" => "Moves where the lens correction is centred, sideways. Helps when your eyes sit wider or narrower than the lenses (like an IPD slider at max). Plus = toward your nose. Pick the setting where the middle looks sharpest and straight lines stay straight when you turn. Apply restarts SteamVR.",
        "lens_shift_y" => "Moves where the lens correction is centred, up or down. Helps if the sharp spot sits higher or lower than your eyes. Plus = up. Apply restarts SteamVR.",
        "color_fringe" => "Removes the red and blue rainbow edges the lenses add. Raise it if you see colour fringes on bright edges; lower it if it adds fringes of its own.",
        "predict_extra_ms" => "How far ahead SteamVR guesses where your head and hands will be. More feels snappier but can overshoot on sudden stops; less feels calmer.",
        "oculus_predict_ms" => "Lets the Oculus software guess your movement too, using how fast you speed up and slow down. Makes quick moves feel tighter.",
        "tracking_rescue" => "When a controller loses tracking and comes back, it glides back into place instead of jumping.",
        "trigger_full_at" => "How hard you squeeze the trigger before the game counts it as fully pressed. 30% = a light squeeze is enough. Full = only when pulled all the way.",
        "grip_full_at" => "How hard you squeeze the grip button before you grab. 30% = a light squeeze grabs. Full = only when squeezed all the way.",
        "release_at" => "Lets go of what you hold a moment before your hand fully opens, so throws leave your hand on time. 1 = barely early, 5 = earliest.",
        "steady_hands" => "Smooths out tiny shakes while your hands are still, so aiming and pointing are steadier. Fast moves and throws are not slowed down.",
        "buzz_boost" => "How strongly the controllers rumble when a game makes them buzz.",
        "grip_pitch" => "Tilts your virtual hands up (+) or down (-). Use it if guns or hands in a game point at a weird angle.",
        "grip_forward" => "Slides your virtual hands forward (+) or back (-) along the controller, if they feel too far out or too close.",
        "refresh_rate" => "Panel refresh rate. Applying a rate can require administrator approval.",
        _ => "Field of view in degrees from straight ahead.",
    }
}
use cv1direct_menu::settings::Selection;
use eframe::egui;
pub fn choices(key: &str) -> Option<(&'static [f64], &'static [&'static str])> {
    Some(match key {
        "trigger_full_at" | "grip_full_at" => (
            &[2., 1., 0.7, 0.5, 0.3],
            &["Full", "Normal", "70%", "50%", "30%"],
        ),
        "release_at" => (
            &[0., 0.35, 0.5, 0.6, 0.75, 0.8],
            &["Off", "1", "2", "3", "4", "5"],
        ),
        "steady_hands" => (&[0., 1., 2., 3.], &["Off", "Light", "Medium", "Strong"]),
        "buzz_boost" => (
            &[1., 2., 4., 100.],
            &["Normal", "Strong", "Stronger", "Max"],
        ),
        "predict_extra_ms" => (&[-3., 0., 3., 6.], &["-3 ms", "Normal", "+3 ms", "+6 ms"]),
        "oculus_predict_ms" => (&[0., 5., 10.], &["Off", "5 ms", "10 ms"]),
        "tracking_rescue" => (&[0., 1.], &["Off", "On"]),
        "grip_pitch" => (
            &[-20., -10., -5., 0., 5., 10., 20.],
            &["-20°", "-10°", "-5°", "0°", "+5°", "+10°", "+20°"],
        ),
        "grip_forward" => (
            &[-4., -2., 0., 2., 4.],
            &["-4 cm", "-2 cm", "0", "+2 cm", "+4 cm"],
        ),
        "color_fringe" => (
            &[70., 85., 100., 115., 130.],
            &["70%", "85%", "Normal", "115%", "130%"],
        ),
        _ => return None,
    })
}
pub fn range(key: &str) -> (i32, i32, i32) {
    match key {
        "refresh_rate" => (60, 165, 1),
        "View up" => (20, 62, 1),
        "View down" | "View outer" => (20, 68, 1),
        "View inner" => (20, 66, 1),
        "hidden_area_percent" => (0, 100, 1),
        "lens_scale" => (94, 106, 1),
        "lens_shift_x" | "lens_shift_y" => (-40, 40, 2),
        _ => (0, 0, 1),
    }
}
const HEADSET_LABEL_WIDTH: f32 = 124.;

fn label_cell(ui: &mut egui::Ui, label: &str, help: Option<&str>, width: f32) {
    ui.allocate_ui_with_layout(
        egui::vec2(width, 26.),
        egui::Layout::left_to_right(egui::Align::Center),
        |ui| {
            ui.set_min_width(width);
            ui.label(label);
            if let Some(help) = help {
                ui.small("ⓘ").on_hover_text(help);
            }
        },
    );
}

pub fn segments(
    ui: &mut egui::Ui,
    label: &str,
    help: Option<&str>,
    labels: &[&str],
    selected: Option<usize>,
) -> Option<usize> {
    let mut clicked = None;
    let width = ui.available_width();
    ui.horizontal(|ui| {
        label_cell(ui, label, help, HEADSET_LABEL_WIDTH);
        let group_width = width - HEADSET_LABEL_WIDTH - ui.spacing().item_spacing.x;
        let segment_width = (group_width - (labels.len() - 1) as f32) / labels.len() as f32;
        ui.spacing_mut().item_spacing.x = 1.;
        for (index, name) in labels.iter().enumerate() {
            let active = selected == Some(index);
            let left = if index == 0 { 7 } else { 0 };
            let right = if index + 1 == labels.len() { 7 } else { 0 };
            let text = egui::RichText::new(*name).color(egui::Color32::from_gray(if active { 20 } else { 240 }));
            let button = egui::Button::new(text)
                .selected(active)
                .fill(egui::Color32::from_gray(if active { 216 } else { 34 }))
                .corner_radius(egui::CornerRadius { nw: left, sw: left, ne: right, se: right })
                .stroke(egui::Stroke::new(1_f32, egui::Color32::from_gray(110)));
            if ui.add_sized([segment_width, 27.], button).clicked() {
                clicked = Some(index);
            }
        }
    });
    clicked
}

pub fn row(ui: &mut egui::Ui, values: &mut Selection, key: &str, label: &str) -> bool {
    let mut touched = false;
    let n = values
        .get(key)
        .and_then(|s| s.parse::<f64>().ok())
        .unwrap_or_default();
    if key == "color_fringe" {
        let (numbers, labels) = choices(key).expect("colour fix presets");
        let selected = numbers.iter().position(|value| *value == n);
        if let Some(index) = segments(ui, label, Some(tip(key)), labels, selected) {
            values.insert(key.into(), numbers[index].to_string());
        }
        return false;
    }
    let label_width = if choices(key).is_some() { 150. } else { HEADSET_LABEL_WIDTH };
    let value_width = 56.;
    let track_width =
        (ui.available_width() - label_width - value_width - 2. * ui.spacing().item_spacing.x)
            .max(48.);
    ui.horizontal(|ui| {
        label_cell(ui, label, Some(tip(key)), label_width);
        if let Some((numbers, labels)) = choices(key) {
            ui.spacing_mut().item_spacing.x = 2.;
            for (v, name) in numbers.iter().zip(labels) {
                let selected = n == *v;
                let label = if selected {
                    egui::RichText::new(*name).color(egui::Color32::from_gray(24))
                } else {
                    egui::RichText::new(*name)
                };
                if ui.selectable_label(selected, label).clicked() {
                    values.insert(key.into(), v.to_string());
                }
            }
        } else {
            let (lo, hi, step) = range(key);
            let mut v = n as i32;
            ui.spacing_mut().slider_width = track_width;
            ui.visuals_mut().widgets.inactive.bg_fill = egui::Color32::from_gray(112);
            let r = ui.add(
                egui::Slider::new(&mut v, lo..=hi)
                    .step_by(step as f64)
                    .show_value(false),
            );
            let value = ui
                .allocate_ui_with_layout(
                    egui::vec2(value_width, 25.),
                    egui::Layout::right_to_left(egui::Align::Center),
                    |ui| {
                        ui.add(
                            egui::DragValue::new(&mut v)
                                .range(lo..=hi)
                                .speed(step as f64)
                                .custom_formatter(|x, _| match key {
                                    "refresh_rate" => format!("{x:.0} Hz"),
                                    "lens_shift_x" | "lens_shift_y" if x == 0. => "Centre".into(),
                                    "lens_shift_x" | "lens_shift_y" => format!("{:+.1}%", x / 10.),
                                    "hidden_area_percent" if x == 0. => "Auto".into(),
                                    "hidden_area_percent" | "lens_scale" => format!("{x:.0}%"),
                                    _ => format!("{x:.0}°"),
                                }),
                        )
                    },
                )
                .inner;
            touched = r.changed() || r.clicked() || r.drag_started() || value.changed();
            if touched {
                let snapped = lo + ((v - lo + step / 2) / step) * step;
                values.insert(key.into(), snapped.clamp(lo, hi).to_string());
            }
        }
    });
    touched
}
