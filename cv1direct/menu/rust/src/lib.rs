mod rates;

pub fn rate_profile(hz: u16) -> Option<(&'static str, &'static str)> {
    let index = hz.checked_sub(60)?;
    let (args, hint) = rates::RATE_PROFILES.get(usize::from(index)).copied()?;
    if hz > 120 {
        Some((args, "Experimental above 120 Hz; tested timing varies by headset."))
    } else {
        Some((args, hint))
    }
}

/// Up, down, outer, and inner angles used by the existing lens table.
pub const FOV_PRESETS: [[u8; 4]; 5] = [
    [42, 48, 44, 36],
    [48, 55, 51, 41],
    [52, 60, 56, 45],
    [62, 68, 56, 45],
    [62, 68, 68, 66],
];

pub fn lens_tangents(angles: [f64; 4]) -> [String; 4] {
    angles.map(|degrees| format!("{:.4}", degrees.to_radians().tan()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rate_profiles_cover_each_supported_rate() {
        for hz in 60..=165 {
            let (args, hint) = rate_profile(hz).unwrap();
            let mut tokens = args.split_whitespace();
            assert_eq!(tokens.next(), Some("-Hz"));
            assert_eq!(tokens.next().unwrap().parse::<u16>().unwrap(), hz);
            assert!(!hint.is_empty());
        }
        assert!(rate_profile(59).is_none());
        assert!(rate_profile(166).is_none());
    }

    #[test]
    fn stock_lens_values_match_driver_script_precision() {
        assert_eq!(
            lens_tangents(FOV_PRESETS[0].map(f64::from)),
            ["0.9004", "1.1106", "0.9657", "0.7265"]
        );
    }
}

pub mod installation;
pub mod profiles;
pub mod settings;
pub mod state;
