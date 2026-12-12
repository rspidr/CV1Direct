fn main() {
    let image = image::open("liquid_glass.png").expect("liquid_glass.png");
    image
        .blur(5.0)
        .save("liquid_glass_blur.png")
        .expect("save blurred liquid-glass texture");
}
