//! A JSON front-end for rslib's search node builder.
//!
//! The C++ shell cannot hand-write SearchNode's protobuf oneof — 21 variants,
//! six of them nested messages — so the shell sends a small JSON tree instead
//! and this module turns it into the very same
//! `anki_proto::search::SearchNode` that the official `build_search_string`
//! service takes. The search string that comes back is therefore produced by
//! rslib itself: the wildcard escaping for field searches, the "any flag"
//! rewrite (`flag:1` means NOT `flag:0`) and the card-template ordinal
//! offset all stay in one place instead of being re-implemented twice.
//!
//! The JSON shape is documented in docs/anki-qt/SEARCH-BUILDER.md.

use anki_proto::search::search_node::{
    CardState, Dupe, Field, FieldSearchMode, Filter, Flag, Group, IdList, Rated, Rating,
};
use anki_proto::search::SearchNode as ProtoSearchNode;
use serde_json::Value;

/// Turn the shell's JSON tree into the official search node.
pub fn node_from_json(value: &Value) -> Result<ProtoSearchNode, String> {
    Ok(ProtoSearchNode {
        filter: Some(build_filter(value)?),
    })
}

fn build_filter(value: &Value) -> Result<Filter, String> {
    let kind = value
        .get("kind")
        .and_then(Value::as_str)
        .ok_or_else(|| "search node needs a \"kind\"".to_string())?;

    match kind {
        // Any Anki search expression. rslib parses it, so this covers
        // everything the text syntax can express.
        "text" => Ok(Filter::ParsableText(string_field(value, "text")?)),
        // Text matched literally: wildcards are escaped instead of honoured.
        "literal" => Ok(Filter::LiteralText(string_field(value, "text")?)),
        "tag" => Ok(Filter::Tag(string_field(value, "name")?)),
        "deck" => Ok(Filter::Deck(string_field(value, "name")?)),
        "notetype" => Ok(Filter::Note(string_field(value, "name")?)),
        "template" => Ok(Filter::Template(uint_field(value, "ordinal")?)),
        "noteId" => Ok(Filter::Nid(int_field(value, "id")? as i64)),
        "noteIds" => {
            let raw = array_field(value, "ids")?;
            let mut ids = Vec::with_capacity(raw.len());
            for entry in raw {
                ids.push(
                    entry
                        .as_i64()
                        .ok_or_else(|| "note id must be a number".to_string())?,
                );
            }
            Ok(Filter::Nids(IdList { ids }))
        }
        "state" => Ok(Filter::CardState(
            card_state(&string_field(value, "state")?)? as i32,
        )),
        // 0 none, 1 any flag, 2 red .. 8 purple.
        "flag" => Ok(Filter::Flag(flag(int_field(value, "flag")?)? as i32)),
        "rated" => {
            let days = uint_field(value, "days")?;
            let rating = Rating::try_from(int_field(value, "rating")?)
                .map_err(|_| "unknown rating".to_string())?;
            Ok(Filter::Rated(Rated {
                days,
                rating: rating as i32,
            }))
        }
        "added" => Ok(Filter::AddedInDays(uint_field(value, "days")?)),
        "edited" => Ok(Filter::EditedInDays(uint_field(value, "days")?)),
        "introduced" => Ok(Filter::IntroducedInDays(uint_field(value, "days")?)),
        "dueOnDay" => Ok(Filter::DueOnDay(int_field(value, "day")?)),
        "dueInDays" => Ok(Filter::DueInDays(int_field(value, "days")?)),
        "field" => {
            let mode = match string_field(value, "mode")?.as_str() {
                "normal" => FieldSearchMode::Normal,
                "regex" => FieldSearchMode::Regex,
                "nocombining" => FieldSearchMode::Nocombining,
                other => return Err(format!("unknown field search mode: {other}")),
            };
            Ok(Filter::Field(Field {
                field_name: string_field(value, "name")?,
                text: string_field(value, "text")?,
                mode: mode as i32,
            }))
        }
        "fieldName" => Ok(Filter::FieldName(string_field(value, "name")?)),
        "dupe" => Ok(Filter::Dupe(Dupe {
            notetype_id: int_field(value, "notetypeId")? as i64,
            first_field: string_field(value, "firstField")?,
        })),
        "negated" => {
            let child = value
                .get("child")
                .ok_or_else(|| "negated node needs a \"child\"".to_string())?;
            Ok(Filter::Negated(Box::new(node_from_json(child)?)))
        }
        "group" => {
            let joiner = match value
                .get("joiner")
                .and_then(Value::as_str)
                .unwrap_or("and")
            {
                "and" => anki_proto::search::search_node::group::Joiner::And,
                "or" => anki_proto::search::search_node::group::Joiner::Or,
                other => return Err(format!("unknown joiner: {other}")),
            };
            let raw = array_field(value, "children")?;
            let mut nodes = Vec::with_capacity(raw.len());
            for child in raw {
                nodes.push(node_from_json(child)?);
            }
            Ok(Filter::Group(Group {
                nodes,
                joiner: joiner as i32,
            }))
        }
        other => Err(format!("unknown search node kind: {other}")),
    }
}

fn card_state(name: &str) -> Result<CardState, String> {
    match name {
        "new" => Ok(CardState::New),
        "learn" => Ok(CardState::Learn),
        "review" => Ok(CardState::Review),
        "due" => Ok(CardState::Due),
        "suspended" => Ok(CardState::Suspended),
        "buried" => Ok(CardState::Buried),
        other => Err(format!("unknown card state: {other}")),
    }
}

fn flag(value: i32) -> Result<Flag, String> {
    Flag::try_from(value).map_err(|_| format!("unknown flag: {value}"))
}

fn field<'a>(value: &'a Value, name: &str) -> Result<&'a Value, String> {
    value
        .get(name)
        .ok_or_else(|| format!("search node needs \"{name}\""))
}

fn string_field(value: &Value, name: &str) -> Result<String, String> {
    field(value, name)?
        .as_str()
        .map(str::to_string)
        .ok_or_else(|| format!("search node \"{name}\" must be a string"))
}

fn array_field<'a>(value: &'a Value, name: &str) -> Result<&'a Vec<Value>, String> {
    field(value, name)?
        .as_array()
        .ok_or_else(|| format!("search node \"{name}\" must be an array"))
}

fn uint_field(value: &Value, name: &str) -> Result<u32, String> {
    let raw = field(value, name)?
        .as_i64()
        .ok_or_else(|| format!("search node \"{name}\" must be a number"))?;
    u32::try_from(raw).map_err(|_| format!("search node \"{name}\" must not be negative"))
}

fn int_field(value: &Value, name: &str) -> Result<i32, String> {
    let raw = field(value, name)?
        .as_i64()
        .ok_or_else(|| format!("search node \"{name}\" must be a number"))?;
    i32::try_from(raw).map_err(|_| format!("search node \"{name}\" is out of range"))
}
