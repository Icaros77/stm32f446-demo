mod core;
mod framer;

pub(crate) use core::Protocol;
pub(crate) use contracts::error::ProtocolError;
pub(crate) use framer::Framer;
pub(crate) use contracts::message::Reply;
pub(crate) use contract::{Refusal, ReplyStatus, WireCommand};



/// The wire format of the bootloader, see bootloader/protocol.c
///
///   request: A5 | cmd | len (u16 LE) | payload | crc32 (u32 LE)
///   reply:   A5 | cmd|0x80 | len (u16 LE) | status, data... | crc32 (u32 LE)
///
/// The CRC-32 (the same as zlib's) covers cmd, len and payload, not the start byte.
/// A request has no status byte; only replies do, so `len` of a reply is data length + 1.
pub mod contract {

    // The numbers of the wire format and the statuses are in the `contracts` crate, next to the
    // traits that are written in terms of them
    pub use contracts::contract::{
        Refusal, ReplyStatus, COMMAND_BYTE_OFFSET, CRC_SIZE, HEADER_SIZE, LENGTH_BYTE_OFFSET, MAX_PAYLOAD_SIZE,
        REPLY_BYTE, START_BYTE, START_BYTE_OFFSET, TOTAL_SIZE,
    };

    /// The commands the bootloader understands. These are the numbers on the wire; the
    /// commands of this program (hello, upload, selftest...) are `ops::CommandKind`.
    #[repr(u8)]
    #[derive(Debug, Copy, Clone, Eq, PartialEq)]
    pub enum WireCommand {
        Hello = 1,
        Erase = 2,
        Write = 3,
        Finish = 4,
        Boot = 5,
    }

    pub fn calc_crc32(bytes: &[u8]) -> u32 {
        crc32fast::hash(bytes)
    }
}
