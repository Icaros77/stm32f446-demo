//! The bytes of an audio packet, built here from the written description and not with the code
//! under test, so a test can tell when that code is wrong.
//!
//! Packet: A6 | seq (u16 LE) | rate in Hz (u16 LE) | count (u16 LE) | count x sample (u16 LE) | crc32 (u32 LE)
//! The crc is the one of zlib and covers every byte before it, the A6 as well.

pub const SYNC: u8 = 0xA6;

/// A whole, valid packet
pub fn packet(seq: u16, rate_hz: u16, samples: &[u16]) -> Vec<u8> {
    let mut bytes = vec![SYNC];
    bytes.extend_from_slice(&seq.to_le_bytes());
    bytes.extend_from_slice(&rate_hz.to_le_bytes());
    bytes.extend_from_slice(&(samples.len() as u16).to_le_bytes());

    for sample in samples {
        bytes.extend_from_slice(&sample.to_le_bytes());
    }

    let crc = crc32fast::hash(&bytes);
    bytes.extend_from_slice(&crc.to_le_bytes());

    bytes
}

/// The same packet with one bit of its crc flipped: everything looks right except the check
pub fn packet_with_bad_crc(seq: u16, rate_hz: u16, samples: &[u16]) -> Vec<u8> {
    let mut bytes = packet(seq, rate_hz, samples);
    let last = bytes.len() - 1;
    bytes[last] ^= 0x01;

    bytes
}

/// A header that promises `count` samples, and nothing after it
pub fn header_only(seq: u16, rate_hz: u16, count: u16) -> Vec<u8> {
    let mut bytes = vec![SYNC];
    bytes.extend_from_slice(&seq.to_le_bytes());
    bytes.extend_from_slice(&rate_hz.to_le_bytes());
    bytes.extend_from_slice(&count.to_le_bytes());

    bytes
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn should_match_the_crc_of_zlib_when_a_packet_is_built() {
        // computed with python zlib, apart from this code
        let expected = [
            0xA6, 0x01, 0x00, 0x80, 0x3E, 0x03, 0x00, 0x00, 0x00, 0x00, 0x08, 0xFF, 0x0F, 0x2B,
            0x1F, 0xD1, 0xA4,
        ];

        let bytes = packet(1, 16000, &[0, 2048, 4095]);

        assert_eq!(bytes, expected);
    }
}
