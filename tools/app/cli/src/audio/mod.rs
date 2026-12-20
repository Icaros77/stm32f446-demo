//! The audio stream of the firmware (a microphone, 16 kHz): packets on the serial port, the
//! lost ones counted, and a WAV file made of the samples.
//!
//! Packet: A6 | seq (u16 LE) | rate in Hz (u16 LE) | count (u16 LE) | count x sample (u16 LE) | crc32 (u32 LE)
//! The crc is the one of zlib (crc32fast) and covers every byte before it, the A6 as well.
//! A sample is the 12 bit value of the ADC, 0 to 4095.

mod capture;
mod gaps;
mod packet;
pub(crate) mod wav;

pub(crate) use capture::{CaptureError, capture};
pub(crate) use gaps::Gaps;
pub(crate) use packet::PacketStream;
