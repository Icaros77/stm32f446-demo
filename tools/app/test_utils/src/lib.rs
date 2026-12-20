//! Helpers shared by the tests of the `app` crate.
//!
//! * `transport::mocks`: an in-memory transport (`LocalTransport`) and the `mockall` mock of
//!   the `Transport` trait of `contracts`
//! * `framer::mocks`: a framer that checks nothing (`LocalFramer`) and the `mockall` mock of the
//!   `Framer` trait of `contracts`
//! * `wire`: build and cut the bytes of the wire format, independent of the code under test
//! * `helper.rs` of `transport` and `framer`: generic set-up and look-at-the-result functions for
//!   the tests of `app` to call, so that `app` does not grow its own copies
//!
//! Nothing in here asserts. `app` has the assertions: these are only the tools to set up a test
//! and to look at what happened. (The few tests in this crate are a safeguard for the tools.)
//!
//! This crate must not depend on `app` (`app` has it as a dev-dependency, a cycle would give
//! the tests two different copies of every `app` type), and `app` must only reach it from
//! `#[cfg(test)]` code.

pub mod audio;
pub mod framer;
pub mod transport;
pub mod wire;

pub use contracts;
