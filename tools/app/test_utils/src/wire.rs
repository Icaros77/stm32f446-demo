//! The bytes of the wire format, built here from the written description and not with the code
//! under test, so a test can tell when that code is wrong.
//!
//! Request:  A5 | cmd | len (u16 LE) | payload | crc32 (u32 LE)
//! Reply:    A5 | cmd|0x80 | len (u16 LE) | status, data... | crc32 (u32 LE)
//! The crc is the one of zlib and covers everything but the start byte.

use contracts::contract::{CRC_SIZE, HEADER_SIZE, REPLY_BYTE, START_BYTE};

/// A request frame, as the host sends it
pub fn request(cmd: u8, payload: &[u8]) -> Vec<u8> {
    let mut frame = vec![START_BYTE, cmd];
    frame.extend_from_slice(&(payload.len() as u16).to_le_bytes());
    frame.extend_from_slice(payload);

    sealed(&frame)
}

/// A reply frame, as the bootloader builds it
pub fn reply(cmd: u8, status: u8, data: &[u8]) -> Vec<u8> {
    let mut frame = vec![START_BYTE, cmd | REPLY_BYTE];
    frame.extend_from_slice(&((data.len() + 1) as u16).to_le_bytes());
    frame.push(status);
    frame.extend_from_slice(data);

    sealed(&frame)
}

/// `frame` is everything but the crc: the crc of everything behind the start byte goes on its end
pub fn sealed(frame: &[u8]) -> Vec<u8> {
    let crc = crc32fast::hash(&frame[1..]);

    let mut sealed = frame.to_vec();
    sealed.extend_from_slice(&crc.to_le_bytes());

    sealed
}

/// Bytes that are easy to tell apart and do not repeat for a while: 0, 1, 2 ... 250, 0, 1 ...
pub fn pattern(len: usize) -> Vec<u8> {
    (0..len).map(|i| (i % 251) as u8).collect()
}

/// Cut what was written into (cmd, payload) requests. The error says what is wrong with the
/// bytes, so the test can show it.
pub fn split_requests(mut written: &[u8]) -> Result<Vec<(u8, Vec<u8>)>, String> {
    let mut requests = Vec::new();

    while !written.is_empty() {
        if written.len() < HEADER_SIZE + CRC_SIZE {
            return Err(format!("{} bytes left, too few for a frame", written.len()));
        }

        if written[0] != START_BYTE {
            return Err(format!("0x{:02X} where a frame should start", written[0]));
        }

        let length = u16::from_le_bytes([written[2], written[3]]) as usize;
        let end = HEADER_SIZE + length + CRC_SIZE;

        if written.len() < end {
            return Err(format!(
                "the length says {length}, only {} bytes are there",
                written.len()
            ));
        }

        let crc = u32::from_le_bytes([
            written[end - 4],
            written[end - 3],
            written[end - 2],
            written[end - 1],
        ]);

        if crc != crc32fast::hash(&written[1..end - CRC_SIZE]) {
            return Err("crc mismatch".to_string());
        }

        requests.push((written[1], written[HEADER_SIZE..end - CRC_SIZE].to_vec()));
        written = &written[end..];
    }

    Ok(requests)
}

#[cfg(test)]
mod tests {

    mod request {
        use crate::wire::request;

        #[test]
        fn should_match_the_known_frame_when_request_is_hello() {
            let frame = request(0x01, &[]);

            assert_eq!(frame, vec![0xA5, 0x01, 0x00, 0x00, 0x25, 0xB3, 0x83, 0xFE]);
        }

        #[test]
        fn should_match_the_known_frame_when_request_is_write() {
            let payload = [0x34, 0x12, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF];

            let frame = request(0x03, &payload);

            assert_eq!(
                frame,
                vec![
                    0xA5, 0x03, 0x08, 0x00, 0x34, 0x12, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF, 0x3F,
                    0x3B, 0xAC, 0x4D
                ]
            );
        }
    }

    mod reply {
        use crate::wire::reply;

        #[test]
        fn should_match_the_known_frame_when_reply_is_hello_with_its_data() {
            let frame = reply(0x01, 0x00, &[0x01, 0x00, 0x02]);

            assert_eq!(
                frame,
                vec![
                    0xA5, 0x81, 0x04, 0x00, 0x00, 0x01, 0x00, 0x02, 0x35, 0x77, 0x50, 0xC7
                ]
            );
        }

        #[test]
        fn should_count_the_status_byte_in_the_length_when_reply_has_no_data() {
            let frame = reply(0x04, 0x05, &[]);

            assert_eq!(&frame[2..4], [0x01, 0x00]);
        }
    }

    mod sealed {
        use crate::wire::{request, sealed};

        #[test]
        fn should_append_the_crc_of_everything_behind_the_start_byte() {
            let frame = [0xA5, 0x01, 0x00, 0x00];

            let result = sealed(&frame);

            assert_eq!(result, request(0x01, &[]));
        }
    }

    mod pattern {
        use crate::wire::pattern;

        #[test]
        fn should_count_up_and_start_again_after_250() {
            let bytes = pattern(253);

            assert_eq!(&bytes[..3], [0, 1, 2]);
            assert_eq!(&bytes[250..], [250, 0, 1]);
        }

        #[test]
        fn should_have_the_length_asked_for() {
            let bytes = pattern(1000);

            assert_eq!(bytes.len(), 1000);
        }
    }

    mod split_requests {
        use crate::wire::{request, split_requests};

        #[test]
        fn should_return_command_and_payload_of_every_request_when_several_were_written() {
            let mut written = request(0x01, &[]);
            written.extend(request(0x03, &[1, 2, 3, 4]));

            let requests = split_requests(&written).unwrap();

            assert_eq!(requests, vec![(0x01, vec![]), (0x03, vec![1, 2, 3, 4])]);
        }

        #[test]
        fn should_return_nothing_when_nothing_was_written() {
            let requests = split_requests(&[]).unwrap();

            assert!(requests.is_empty());
        }

        #[test]
        fn should_fail_when_the_crc_is_wrong() {
            let mut written = request(0x01, &[]);
            let last = written.len() - 1;
            written[last] ^= 0xFF;

            let result = split_requests(&written);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_the_bytes_do_not_start_with_the_start_byte() {
            let written = [0x00u8; 8];

            let result = split_requests(&written);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_the_last_frame_is_cut_short() {
            let written = request(0x03, &[1, 2, 3, 4]);

            let result = split_requests(&written[..written.len() - 2]);

            assert!(result.is_err());
        }
    }
}
