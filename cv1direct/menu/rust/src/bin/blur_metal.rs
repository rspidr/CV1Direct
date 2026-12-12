fn main() {
    let image = image::open("metal_background.png").expect("metal_background.png");
    image
        .blur(18.0)
        .save("metal_background_blur.png")
        .expect("save blurred texture");
}
