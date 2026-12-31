//! siteb: a small static site generator (Sitebench, spec/m3.md).
//!
//! The library holds every stage; `src/main.rs` is a thin CLI over
//! [`site::build`].

pub mod blocks;
pub mod cache;
pub mod config;
pub mod diag;
pub mod discover;
pub mod escape;
pub mod facts;
pub mod frontmatter;
pub mod inline;
pub mod links;
pub mod page;
pub mod render;
pub mod site;
pub mod slug;
pub mod stats;
pub mod template;
pub mod terms;
pub mod text;
