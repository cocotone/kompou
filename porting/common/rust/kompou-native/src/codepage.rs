//! Code page conversion with encoding_rs, the converter the msi crate uses for the database strings: what the
//! compatibility layer answers for "can this text be represented" is then what the crate writes.
//!
//! Only the ANSI code pages of the cultures kompou knows. The differences between encoding_rs and Windows (936, 950;
//! Phase 0) are corrected by a table in Phase 4.

use crate::{arg_bytes, give_bytes, guard, Error, Result};
use encoding_rs::{DecoderResult, EncoderResult, Encoding};
use std::ffi::c_char;

pub fn encoding_for(codepage: i32) -> Result<&'static Encoding> {
    Ok(match codepage {
        874 => encoding_rs::WINDOWS_874,
        932 => encoding_rs::SHIFT_JIS,
        936 => encoding_rs::GBK,
        949 => encoding_rs::EUC_KR,
        950 => encoding_rs::BIG5,
        1250 => encoding_rs::WINDOWS_1250,
        1251 => encoding_rs::WINDOWS_1251,
        1252 => encoding_rs::WINDOWS_1252,
        1253 => encoding_rs::WINDOWS_1253,
        1254 => encoding_rs::WINDOWS_1254,
        1255 => encoding_rs::WINDOWS_1255,
        1256 => encoding_rs::WINDOWS_1256,
        1257 => encoding_rs::WINDOWS_1257,
        1258 => encoding_rs::WINDOWS_1258,
        _ => {
            return Err(Error::unsupported(format!(
                "code page {codepage} is not supported by the rust backend (874, 932, 936, 949, 950, 1250-1258)"
            )))
        }
    })
}

/// Encodes without best fit: an unmappable character becomes '?' and is reported.
pub fn encode(codepage: i32, text: &str) -> Result<(Vec<u8>, bool)> {
    let mut encoder = encoding_for(codepage)?.new_encoder();
    let mut out = Vec::with_capacity(text.len());
    let mut buffer = [0u8; 1024];
    let mut read_total = 0;
    let mut unmappable = false;
    loop {
        let (result, read, written) =
            encoder.encode_from_utf8_without_replacement(&text[read_total..], &mut buffer, true);
        read_total += read;
        out.extend_from_slice(&buffer[..written]);
        match result {
            EncoderResult::InputEmpty => break,
            EncoderResult::OutputFull => {}
            EncoderResult::Unmappable(_) => {
                unmappable = true;
                out.push(b'?');
            }
        }
    }
    Ok((out, unmappable))
}

/// Decodes; with `strict`, malformed input is an error, otherwise it becomes U+FFFD.
pub fn decode(codepage: i32, bytes: &[u8], strict: bool) -> Result<String> {
    let encoding = encoding_for(codepage)?;
    if !strict {
        return Ok(encoding.decode_without_bom_handling(bytes).0.into_owned());
    }
    let mut decoder = encoding.new_decoder_without_bom_handling();
    let mut out = String::with_capacity(bytes.len() * 3 + 16);
    let (result, _) = decoder.decode_to_string_without_replacement(bytes, &mut out, true);
    match result {
        DecoderResult::InputEmpty => Ok(out),
        DecoderResult::OutputFull => Err(Error::invalid("decoding buffer too small")),
        DecoderResult::Malformed(_, _) => {
            Err(Error::invalid(format!("the bytes are not valid in code page {codepage}")))
        }
    }
}

#[no_mangle]
pub extern "C" fn kompoun_codepage_encode(
    codepage: i32,
    utf8: *const c_char,
    length: usize,
    out: *mut *mut u8,
    out_length: *mut usize,
    unmappable: *mut u8,
) -> i32 {
    guard(|| {
        let bytes = arg_bytes(utf8 as *const u8, length)?;
        let text = std::str::from_utf8(bytes).map_err(|_| Error::invalid("text is not UTF-8"))?;
        let (encoded, lost) = encode(codepage, text)?;
        if !unmappable.is_null() {
            unsafe { *unmappable = u8::from(lost) };
        }
        give_bytes(encoded, out, out_length)
    })
}

#[no_mangle]
pub extern "C" fn kompoun_codepage_decode(
    codepage: i32,
    bytes: *const u8,
    length: usize,
    strict: u8,
    utf8: *mut *mut u8,
    utf8_length: *mut usize,
) -> i32 {
    guard(|| {
        let text = decode(codepage, arg_bytes(bytes, length)?, strict != 0)?;
        give_bytes(text.into_bytes(), utf8, utf8_length)
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn japanese() {
        let (bytes, lost) = encode(932, "日本語").unwrap();
        assert_eq!(bytes, b"\x93\xfa\x96\x7b\x8c\xea");
        assert!(!lost);
        assert_eq!(decode(932, &bytes, true).unwrap(), "日本語");
    }

    #[test]
    fn unmappable_is_reported() {
        let (bytes, lost) = encode(1252, "a\u{3042}b").unwrap();
        assert_eq!(bytes, b"a?b");
        assert!(lost);
    }

    #[test]
    fn thai() {
        assert_eq!(encode(874, "\u{0e01}").unwrap().0, b"\xa1");
    }

    #[test]
    fn malformed() {
        assert!(decode(932, b"\x81", true).is_err());
        assert_eq!(decode(932, b"\x81", false).unwrap(), "\u{fffd}");
    }

    #[test]
    fn other_code_pages_are_refused() {
        assert_eq!(encode(65001, "a").unwrap_err().code, crate::UNSUPPORTED);
        assert_eq!(encode(0, "a").unwrap_err().code, crate::UNSUPPORTED);
    }
}
