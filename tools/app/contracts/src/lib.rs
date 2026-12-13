//! The traits of the `app` crate with the errors and the reply type that belong to them, in a crate of
//! their own, so that code that implements them for the tests (`test_utils`) does not need to
//! depend on `app`.
//!
//! The traits here are copies of the ones in `app`; once `app` uses this crate for them, a mock
//! made against this crate is a mock of what `app` uses.

pub mod contract;
pub mod error;
pub mod framer;
pub mod message;
pub mod transport;
