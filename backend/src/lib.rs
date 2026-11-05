// C ABI over anki's protobuf service surface, the same one AnkiDroid uses.
// Everything returned to the caller is allocated here and must be released
// with the matching anki_free_* call, since this library is built with
// crt-static and has its own CRT heap.

use std::collections::HashMap;
use std::ffi::{c_char, CString};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Mutex, OnceLock};

use anki::backend::init_backend;
use anki::backend::Backend;
use anki_proto::backend::BackendError;
use prost::Message;

pub mod api;

pub const ANKI_OK: i32 = 0;
pub const ANKI_ERR: i32 = 1;

static NEXT_HANDLE: AtomicU64 = AtomicU64::new(1);
static BACKENDS: OnceLock<Mutex<HashMap<u64, Backend>>> = OnceLock::new();

fn backends() -> &'static Mutex<HashMap<u64, Backend>> {
    BACKENDS.get_or_init(Default::default)
}

unsafe fn read_slice<'a>(ptr: *const u8, len: u32) -> &'a [u8] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        std::slice::from_raw_parts(ptr, len as usize)
    }
}

unsafe fn set_error(out_err: *mut *mut c_char, message: impl Into<String>) -> i32 {
    if !out_err.is_null() {
        let text = message.into();
        let cstring = CString::new(text).unwrap_or_else(|_| CString::new("backend error").unwrap());
        *out_err = cstring.into_raw();
    }
    ANKI_ERR
}

unsafe fn set_bytes(out: *mut *mut u8, out_len: *mut u32, bytes: Vec<u8>) {
    if bytes.is_empty() {
        if !out.is_null() {
            *out = std::ptr::null_mut();
        }
        if !out_len.is_null() {
            *out_len = 0;
        }
        return;
    }
    let boxed: Box<[u8]> = bytes.into_boxed_slice();
    if !out_len.is_null() {
        *out_len = boxed.len() as u32;
    }
    if !out.is_null() {
        *out = Box::into_raw(boxed) as *mut u8;
    }
}

/// input: protobuf-encoded anki.backend.BackendInit
#[no_mangle]
pub unsafe extern "C" fn anki_backend_init(
    init: *const u8,
    init_len: u32,
    out_handle: *mut u64,
    out_err: *mut *mut c_char,
) -> i32 {
    if out_handle.is_null() {
        return ANKI_ERR;
    }
    *out_handle = 0;
    match init_backend(read_slice(init, init_len)) {
        Ok(backend) => {
            let handle = NEXT_HANDLE.fetch_add(1, Ordering::Relaxed);
            backends().lock().unwrap().insert(handle, backend);
            *out_handle = handle;
            ANKI_OK
        }
        Err(error) => set_error(out_err, error),
    }
}

#[no_mangle]
pub unsafe extern "C" fn anki_backend_run(
    handle: u64,
    service: u32,
    method: u32,
    input: *const u8,
    input_len: u32,
    out: *mut *mut u8,
    out_len: *mut u32,
    out_err: *mut *mut c_char,
) -> i32 {
    let backend = {
        let guard = backends().lock().unwrap();
        match guard.get(&handle) {
            Some(backend) => backend.clone(),
            None => return set_error(out_err, format!("unknown backend handle: {handle}")),
        }
    };
    match backend.run_service_method(service, method, read_slice(input, input_len)) {
        Ok(bytes) => {
            set_bytes(out, out_len, bytes);
            ANKI_OK
        }
        Err(encoded) => {
            let message = match BackendError::decode(encoded.as_slice()) {
                Ok(error) if !error.message.is_empty() => error.message,
                Ok(error) => format!("backend error, kind {}", error.kind),
                Err(_) => format!("backend error ({} bytes, undecodable)", encoded.len()),
            };
            set_error(out_err, message)
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn anki_backend_close(handle: u64) -> i32 {
    match backends().lock().unwrap().remove(&handle) {
        Some(_) => ANKI_OK,
        None => ANKI_ERR,
    }
}

#[no_mangle]
pub unsafe extern "C" fn anki_buildhash(out: *mut *mut c_char) -> i32 {
    if out.is_null() {
        return ANKI_ERR;
    }
    *out = CString::new(anki::version::buildhash()).unwrap().into_raw();
    ANKI_OK
}

/// len must match the value returned alongside the pointer.
#[no_mangle]
pub unsafe extern "C" fn anki_free_bytes(ptr: *mut u8, len: u32) {
    if ptr.is_null() || len == 0 {
        return;
    }
    drop(Vec::from_raw_parts(ptr, len as usize, len as usize));
}

#[no_mangle]
pub unsafe extern "C" fn anki_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        drop(CString::from_raw(ptr));
    }
}
