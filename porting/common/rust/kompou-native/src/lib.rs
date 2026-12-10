//! kompou-native: the rust backend of kompou on macOS / Linux.
//!
//! A C ABI (include/kompou_native.h) over the msi crate (databases), the cab crate (cabinets) and encoding_rs (code
//! pages). porting/common/rust/src implements the Win32 compatibility layer's msi.h / msiquery.h, fci.h / fdi.h and
//! the code page conversion with it.
//!
//! Every entry point runs inside `catch_unwind`: the crates panic on some inputs (more strings than the msi crate can
//! write, some malformed files), and a panic must not cross into C++. The panic message becomes the error message.

mod cab;
mod codepage;
mod db;

use std::cell::RefCell;
use std::ffi::{c_char, CStr, CString};
use std::io;
use std::panic::{self, AssertUnwindSafe};
use std::sync::Once;

pub const OK: i32 = 0;
pub const IO: i32 = 1;
pub const INVALID: i32 = 2;
pub const NOT_FOUND: i32 = 3;
pub const EXISTS: i32 = 4;
pub const UNSUPPORTED: i32 = 5;
pub const PANIC: i32 = 6;

/// An error for the C side: a status code and a message.
#[derive(Debug)]
pub struct Error {
    pub code: i32,
    pub message: String,
}

impl Error {
    pub fn new(code: i32, message: impl Into<String>) -> Self {
        Self { code, message: message.into() }
    }
    pub fn invalid(message: impl Into<String>) -> Self {
        Self::new(INVALID, message)
    }
    pub fn unsupported(message: impl Into<String>) -> Self {
        Self::new(UNSUPPORTED, message)
    }
}

impl From<io::Error> for Error {
    fn from(e: io::Error) -> Self {
        let code = match e.kind() {
            io::ErrorKind::NotFound => NOT_FOUND,
            io::ErrorKind::AlreadyExists => EXISTS,
            io::ErrorKind::InvalidInput | io::ErrorKind::InvalidData => INVALID,
            io::ErrorKind::Unsupported => UNSUPPORTED,
            _ => IO,
        };
        Self::new(code, e.to_string())
    }
}

pub type Result<T> = std::result::Result<T, Error>;

thread_local! {
    static LAST_ERROR: RefCell<CString> = RefCell::new(CString::default());
    static PANIC_MESSAGE: RefCell<Option<String>> = const { RefCell::new(None) };
}

fn set_last_error(message: &str) {
    let text = CString::new(message.replace('\0', " ")).unwrap_or_default();
    LAST_ERROR.with(|e| *e.borrow_mut() = text);
}

/// The panic hook keeps the message for the error instead of printing it: kompou reports it as a diagnostic.
fn install_panic_hook() {
    static ONCE: Once = Once::new();
    ONCE.call_once(|| {
        panic::set_hook(Box::new(|info| {
            let payload = info.payload();
            let text = if let Some(s) = payload.downcast_ref::<&str>() {
                (*s).to_string()
            } else if let Some(s) = payload.downcast_ref::<String>() {
                s.clone()
            } else {
                "unknown panic".to_string()
            };
            let place = info.location().map(|l| format!(" ({}:{})", l.file(), l.line())).unwrap_or_default();
            PANIC_MESSAGE.with(|m| *m.borrow_mut() = Some(format!("{text}{place}")));
        }));
    });
}

/// Runs an entry point: returns its status, records the message of an error or a panic.
pub(crate) fn guard(f: impl FnOnce() -> Result<()>) -> i32 {
    install_panic_hook();
    match panic::catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => OK,
        Ok(Err(e)) => {
            set_last_error(&e.message);
            e.code
        }
        Err(_) => {
            let text = PANIC_MESSAGE.with(|m| m.borrow_mut().take()).unwrap_or_else(|| "unknown panic".into());
            set_last_error(&format!("the rust backend failed: {text}"));
            PANIC
        }
    }
}

/// A NUL-terminated UTF-8 argument.
pub(crate) fn arg_str<'a>(p: *const c_char, what: &str) -> Result<&'a str> {
    if p.is_null() {
        return Err(Error::invalid(format!("{what} is null")));
    }
    unsafe { CStr::from_ptr(p) }.to_str().map_err(|_| Error::invalid(format!("{what} is not UTF-8")))
}

/// A byte buffer argument.
pub(crate) fn arg_bytes<'a>(p: *const u8, len: usize) -> Result<&'a [u8]> {
    if len == 0 {
        return Ok(&[]);
    }
    if p.is_null() {
        return Err(Error::invalid("buffer is null"));
    }
    Ok(unsafe { std::slice::from_raw_parts(p, len) })
}

/// Hands a buffer to C (released with kompoun_free_bytes).
pub(crate) fn give_bytes(bytes: Vec<u8>, data: *mut *mut u8, length: *mut usize) -> Result<()> {
    if data.is_null() || length.is_null() {
        return Err(Error::invalid("output pointer is null"));
    }
    let boxed = bytes.into_boxed_slice();
    let len = boxed.len();
    let ptr = Box::into_raw(boxed) as *mut u8;
    unsafe {
        *data = ptr;
        *length = len;
    }
    Ok(())
}

#[no_mangle]
pub extern "C" fn kompoun_last_error() -> *const c_char {
    LAST_ERROR.with(|e| e.borrow().as_ptr())
}

#[no_mangle]
pub extern "C" fn kompoun_free_bytes(data: *mut u8, length: usize) {
    if !data.is_null() {
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(data, length)) });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn panics_become_errors() {
        let code = guard(|| panic!("boom"));
        assert_eq!(code, PANIC);
        let text = unsafe { CStr::from_ptr(kompoun_last_error()) }.to_str().unwrap().to_string();
        assert!(text.starts_with("the rust backend failed: boom"), "{text}");
    }

    #[test]
    fn errors_keep_their_message() {
        assert_eq!(guard(|| Err(Error::unsupported("not here"))), UNSUPPORTED);
        let text = unsafe { CStr::from_ptr(kompoun_last_error()) }.to_str().unwrap().to_string();
        assert_eq!(text, "not here");
    }
}
