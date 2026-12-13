//! The numbers of the wire format that the traits and their frames are written in terms of.
//! Request:  A5 | cmd | len (u16 LE) | payload | crc32 (u32 LE)
//! Reply:    A5 | cmd|0x80 | len (u16 LE) | status, data... | crc32 (u32 LE)

pub const START_BYTE: u8 = 0xA5;
pub const REPLY_BYTE: u8 = 0x80;

pub const MAX_PAYLOAD_SIZE: usize = 512;
pub const HEADER_SIZE: usize = 4;
pub const CRC_SIZE: usize = 4;

/// The biggest frame there is
pub const TOTAL_SIZE: usize = HEADER_SIZE + MAX_PAYLOAD_SIZE + CRC_SIZE;

pub const START_BYTE_OFFSET: usize = 0;
pub const COMMAND_BYTE_OFFSET: usize = 1;
pub const LENGTH_BYTE_OFFSET: usize = 2; // the length is a u16: bytes 2 and 3

#[repr(u8)]
#[derive(Debug, Copy, Clone, Eq, PartialEq)]
pub enum ReplyStatus {
    OK = 0,
    BadCrc = 1,
    BadLength = 2,
    BadCommand = 3,
    HandlerFailed = 4,
    NotReady = 5,
}

impl TryFrom<u8> for ReplyStatus {
    type Error = ();

    fn try_from(value: u8) -> Result<Self, Self::Error> {
        match value {
            0 => Ok(ReplyStatus::OK),
            1 => Ok(ReplyStatus::BadCrc),
            2 => Ok(ReplyStatus::BadLength),
            3 => Ok(ReplyStatus::BadCommand),
            4 => Ok(ReplyStatus::HandlerFailed),
            5 => Ok(ReplyStatus::NotReady),
            _ => Err(()),
        }
    }
}

/// Why the bootloader said no: every status of a reply except OK
#[derive(Debug, Copy, Clone, Eq, PartialEq)]
pub enum Refusal {
    BadCrc,
    BadLength,
    BadCommand,
    HandlerFailed,
    NotReady,
}

impl TryFrom<ReplyStatus> for Refusal {
    /// OK is not a refusal
    type Error = ();

    fn try_from(status: ReplyStatus) -> Result<Self, Self::Error> {
        match status {
            ReplyStatus::OK => Err(()),
            ReplyStatus::BadCrc => Ok(Refusal::BadCrc),
            ReplyStatus::BadLength => Ok(Refusal::BadLength),
            ReplyStatus::BadCommand => Ok(Refusal::BadCommand),
            ReplyStatus::HandlerFailed => Ok(Refusal::HandlerFailed),
            ReplyStatus::NotReady => Ok(Refusal::NotReady),
        }
    }
}

impl std::fmt::Display for Refusal {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            Refusal::BadCrc => write!(f, "the bootloader reported a bad crc for our request"),
            Refusal::BadLength => write!(f, "the bootloader reported a bad length"),
            Refusal::BadCommand => write!(f, "the bootloader reported a bad command"),
            Refusal::HandlerFailed => {
                write!(f, "the bootloader reported that the operation failed")
            }
            Refusal::NotReady => write!(
                f,
                "the bootloader is not ready for that (no verified image yet)"
            ),
        }
    }
}

#[cfg(test)]
mod tests {

    mod reply_status {
        use crate::contract::ReplyStatus;

        #[test]
        fn should_convert_every_known_byte_when_status_is_in_range() {
            let statuses = [
                (0, ReplyStatus::OK),
                (1, ReplyStatus::BadCrc),
                (2, ReplyStatus::BadLength),
                (3, ReplyStatus::BadCommand),
                (4, ReplyStatus::HandlerFailed),
                (5, ReplyStatus::NotReady),
            ];

            for (byte, expected) in statuses {
                let result = ReplyStatus::try_from(byte);

                assert_eq!(result, Ok(expected), "byte {byte}");
            }
        }

        #[test]
        fn should_fail_when_byte_is_not_a_status() {
            let result = ReplyStatus::try_from(6u8);

            assert!(result.is_err());
        }
    }

    mod refusal {
        use crate::contract::{Refusal, ReplyStatus};

        #[test]
        fn should_fail_when_status_is_ok() {
            let result = Refusal::try_from(ReplyStatus::OK);

            assert!(result.is_err());
        }

        #[test]
        fn should_convert_every_error_status_when_status_is_not_ok() {
            let statuses = [
                (ReplyStatus::BadCrc, Refusal::BadCrc),
                (ReplyStatus::BadLength, Refusal::BadLength),
                (ReplyStatus::BadCommand, Refusal::BadCommand),
                (ReplyStatus::HandlerFailed, Refusal::HandlerFailed),
                (ReplyStatus::NotReady, Refusal::NotReady),
            ];

            for (status, expected) in statuses {
                let result = Refusal::try_from(status);

                assert_eq!(result, Ok(expected), "{status:?}");
            }
        }

        #[test]
        fn should_say_who_refused_when_displayed() {
            let text = Refusal::NotReady.to_string();

            assert!(text.contains("bootloader"));
        }
    }
}
