use std::{ffi::CStr, fmt};

use reco_sys as sys;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[non_exhaustive]
pub enum Error {
    InvalidArgument,
    BufferTooSmall,
    CryptoInit,
    Malformed,
    Unknown(i32),
}

impl Error {
    fn status(self) -> sys::reco_status {
        match self {
            Error::InvalidArgument => sys::RECO_ERR_INVALID_ARGUMENT,
            Error::BufferTooSmall => sys::RECO_ERR_BUFFER_TOO_SMALL,
            Error::CryptoInit => sys::RECO_ERR_CRYPTO_INIT,
            Error::Malformed => sys::RECO_ERR_MALFORMED,
            Error::Unknown(status) => status,
        }
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let text = unsafe { CStr::from_ptr(sys::reco_status_text(self.status())) };
        f.write_str(&text.to_string_lossy())
    }
}

impl std::error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

fn check(status: sys::reco_status) -> Result<()> {
    match status {
        sys::RECO_OK => Ok(()),
        sys::RECO_ERR_INVALID_ARGUMENT => Err(Error::InvalidArgument),
        sys::RECO_ERR_BUFFER_TOO_SMALL => Err(Error::BufferTooSmall),
        sys::RECO_ERR_CRYPTO_INIT => Err(Error::CryptoInit),
        sys::RECO_ERR_MALFORMED => Err(Error::Malformed),
        other => Err(Error::Unknown(other)),
    }
}

pub fn init() -> Result<()> {
    check(unsafe { sys::reco_init() })
}

pub fn version() -> &'static str {
    unsafe { CStr::from_ptr(sys::reco_version()) }
        .to_str()
        .expect("version is ASCII")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn init_works_twice() {
        assert_eq!(init(), Ok(()));
        assert_eq!(init(), Ok(()));
    }

    #[test]
    fn c_and_rust_have_the_same_version() {
        assert_eq!(version(), env!("CARGO_PKG_VERSION"));
    }

    #[test]
    fn errors_use_the_text_from_c() {
        assert_eq!(check(-2), Err(Error::BufferTooSmall));
        assert_eq!(Error::BufferTooSmall.to_string(), "buffer too small");
        assert_eq!(check(-999), Err(Error::Unknown(-999)));
        assert_eq!(Error::Unknown(-999).to_string(), "unknown status");
    }
}
