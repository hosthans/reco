fn main() -> reco::Result<()> {
    reco::init()?;
    println!("reco {} from Rust", reco::version());
    Ok(())
}
