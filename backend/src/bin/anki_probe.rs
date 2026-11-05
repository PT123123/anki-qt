// End-to-end smoke test of the C ABI: fresh collection -> add deck -> read
// deck names back. Doubles as the first machine gate for the backend bridge.

use std::ffi::{c_char, CStr};
use std::path::PathBuf;

use anki_cxx::api;
use anki_cxx::{
    anki_backend_close, anki_backend_init, anki_backend_run, anki_buildhash, anki_free_bytes,
    anki_free_string,
};
use anki_proto::backend::BackendInit;
use anki_proto::collection::CloseCollectionRequest;
use anki_proto::collection::OpenCollectionRequest;
use anki_proto::collection::OpChangesWithId;
use anki_proto::decks::Deck;
use anki_proto::decks::DeckNames;
use anki_proto::decks::GetDeckNamesRequest;
use prost::Message;

const NEW_DECK_NAME: &str = "探针牌组";

unsafe fn take_error_string(ptr: *mut c_char) -> String {
    if ptr.is_null() {
        return "(no message)".into();
    }
    let text = CStr::from_ptr(ptr).to_string_lossy().into_owned();
    anki_free_string(ptr);
    text
}

unsafe fn run(handle: u64, service: u32, method: u32, input: &[u8]) -> Result<Vec<u8>, String> {
    let mut out: *mut u8 = std::ptr::null_mut();
    let mut out_len: u32 = 0;
    let mut out_err: *mut c_char = std::ptr::null_mut();
    let code = anki_backend_run(
        handle,
        service,
        method,
        input.as_ptr(),
        input.len() as u32,
        &mut out,
        &mut out_len,
        &mut out_err,
    );
    if code == 0 {
        if out.is_null() {
            return Ok(Vec::new());
        }
        let bytes = std::slice::from_raw_parts(out, out_len as usize).to_vec();
        anki_free_bytes(out, out_len);
        Ok(bytes)
    } else {
        Err(take_error_string(out_err))
    }
}

fn die(context: &str, message: impl Into<String>) -> ! {
    println!("FAIL[{context}]: {}", message.into());
    std::process::exit(1)
}

fn expect(result: Result<Vec<u8>, String>, context: &str) -> Vec<u8> {
    result.unwrap_or_else(|error| die(context, error))
}

unsafe fn take_buildhash() -> String {
    let mut ptr: *mut c_char = std::ptr::null_mut();
    if anki_buildhash(&mut ptr) != 0 {
        die("buildhash", "anki_buildhash returned an error");
    }
    take_error_string(ptr)
}

fn probe_dir() -> PathBuf {
    let dir = match std::env::var_os("ANKI_QT_PROBE_DIR") {
        Some(path) => PathBuf::from(path),
        None => std::env::temp_dir().join("anki-qt-probe"),
    };
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).expect("create probe dir");
    dir
}

fn deck_names(handle: u64) -> Vec<(i64, String)> {
    let request = GetDeckNamesRequest {
        skip_empty_default: false,
        include_filtered: true,
    };
    let raw = expect(
        unsafe { run(handle, api::SVC_DECKS, api::DECKS_GET_NAMES, &request.encode_to_vec()) },
        "get_deck_names",
    );
    match DeckNames::decode(raw.as_slice()) {
        Ok(names) => names.entries.into_iter().map(|e| (e.id, e.name)).collect(),
        Err(error) => die("decode deck names", error.to_string()),
    }
}

fn main() {
    let buildhash = unsafe { take_buildhash() };
    println!("buildhash: {buildhash}");

    let dir = probe_dir();
    let init = BackendInit {
        preferred_langs: vec!["en".into()],
        locale_folder_path: String::new(),
        server: false,
    };
    let mut handle: u64 = 0;
    let mut err: *mut c_char = std::ptr::null_mut();
    let encoded = init.encode_to_vec();
    if unsafe { anki_backend_init(encoded.as_ptr(), encoded.len() as u32, &mut handle, &mut err) }
        != 0
    {
        die("init", unsafe { take_error_string(err) });
    }
    println!("backend handle: {handle}");

    let open = OpenCollectionRequest {
        collection_path: dir.join("collection.anki2").to_string_lossy().into_owned(),
        media_folder_path: dir.join("media").to_string_lossy().into_owned(),
        media_db_path: dir.join("media.db").to_string_lossy().into_owned(),
    };
    expect(
        unsafe { run(handle, api::SVC_COLLECTION, api::COL_OPEN, &open.encode_to_vec()) },
        "open_collection",
    );
    println!("opened fresh collection at {}", dir.display());

    let before = deck_names(handle);
    println!(
        "decks after open: {:?}",
        before.iter().map(|(_, n)| n).collect::<Vec<_>>()
    );

    let add = Deck {
        id: 0,
        name: NEW_DECK_NAME.into(),
        mtime_secs: 0,
        usn: 0,
        common: None,
        kind: Some(anki_proto::decks::deck::Kind::Normal(
            anki_proto::decks::deck::Normal::default(),
        )),
    };
    let raw = expect(
        unsafe { run(handle, api::SVC_DECKS, api::DECKS_ADD, &add.encode_to_vec()) },
        "add_deck",
    );
    let added = match OpChangesWithId::decode(raw.as_slice()) {
        Ok(reply) => reply.id,
        Err(error) => die("decode add_deck reply", error.to_string()),
    };
    println!("added deck id: {added}");

    let after = deck_names(handle);
    println!(
        "decks after add: {:?}",
        after.iter().map(|(_, n)| n).collect::<Vec<_>>()
    );

    let close = CloseCollectionRequest {
        downgrade_to_schema11: false,
    };
    expect(
        unsafe { run(handle, api::SVC_COLLECTION, api::COL_CLOSE, &close.encode_to_vec()) },
        "close_collection",
    );
    unsafe { anki_backend_close(handle) };

    // control: the name must be absent from the pre-add listing, so a passing
    // round trip cannot come from a stale collection.
    let absent_before = !before.iter().any(|(_, name)| name == NEW_DECK_NAME);
    let has_default = before.iter().any(|(_, name)| name == "Default");
    let added_round_tripped = after
        .iter()
        .any(|(id, name)| *id == added && name == NEW_DECK_NAME);
    if !(absent_before && has_default && added_round_tripped && !buildhash.is_empty()) {
        die(
            "assertions",
            format!(
                "absent_before={absent_before} has_default={has_default} \
                 added_round_tripped={added_round_tripped} buildhash_empty={}",
                buildhash.is_empty()
            ),
        );
    }
    println!("PASS");
}
