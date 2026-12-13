use crate::protocol::contract::{
    COMMAND_BYTE_OFFSET, CRC_SIZE, HEADER_SIZE, LENGTH_BYTE_OFFSET, MAX_PAYLOAD_SIZE, START_BYTE,
    START_BYTE_OFFSET, TOTAL_SIZE,
};
use crate::protocol::framer::Framer;
use crate::protocol::{ProtocolError, Reply};
use crate::transport::Transport;

/// Bytes that are not a frame start are skipped while looking for one. A board that is
/// running its app instead of the bootloader streams text forever, so stop at some point.
const MAX_SKIPPED_BYTES: usize = 4096;

pub(crate) struct UartFramer;

impl Framer for UartFramer {
    /// `request` is the command byte followed by its payload
    fn encode(&self, request: &[u8]) -> Result<Vec<u8>, ProtocolError> {
        let (&command, payload) = request.split_first().ok_or(ProtocolError::InvalidRequest(
            "a request needs at least its command byte".to_string(),
        ))?;

        if payload.len() > MAX_PAYLOAD_SIZE {
            return Err(ProtocolError::InvalidRequest(format!(
                "payload of {} bytes, the most a frame takes is {MAX_PAYLOAD_SIZE}",
                payload.len()
            )));
        }

        let total_size = HEADER_SIZE + payload.len() + CRC_SIZE;

        let frame = encode::EncodeFrameBuilder::new(total_size)
            .encode_start_byte()
            .encode_command(command)
            .encode_length(payload.len() as u16)
            .encode_payload(payload)
            .encode_crc()
            .build();

        Ok(frame)
    }

    fn read_frame(&self, transport: &dyn Transport) -> Result<Vec<u8>, ProtocolError> {
        let mut buf = [0u8; TOTAL_SIZE];
        let mut skipped = 0usize;

        // A UART is a stream with no boundaries: look for the start byte first
        loop {
            transport.read_exact(&mut buf[START_BYTE_OFFSET..COMMAND_BYTE_OFFSET])?;

            if buf[START_BYTE_OFFSET] == START_BYTE {
                break;
            }

            skipped += 1;
            if skipped > MAX_SKIPPED_BYTES {
                return Err(ProtocolError::BadReply(
                    "no frame start in the incoming bytes".to_string(),
                ));
            }
        }

        transport.read_exact(&mut buf[COMMAND_BYTE_OFFSET..HEADER_SIZE])?;

        let length =
            u16::from_le_bytes([buf[LENGTH_BYTE_OFFSET], buf[LENGTH_BYTE_OFFSET + 1]]) as usize;

        // Check before reading on: a garbage length must not make us wait for 64 KiB
        if length > MAX_PAYLOAD_SIZE {
            return Err(ProtocolError::BadReply(format!("invalid length {length}")));
        }

        let end = HEADER_SIZE + length + CRC_SIZE;

        transport.read_exact(&mut buf[HEADER_SIZE..end])?;

        Ok(buf[..end].to_vec())
    }

    fn decode(&self, rx_frame: &[u8]) -> Result<Reply, ProtocolError> {
        // structure first (start, length), then the crc, and only then what the bytes mean:
        // a damaged frame is reported as damaged, not as a "bad command"
        let frame = decode::DecodeFrameBuilder::new(rx_frame)?
            .decode_start_byte()?
            .decode_length()?
            .decode_crc()?
            .decode_command_reply_byte()?
            .decode_reply_status_byte()?
            .build();

        Ok(frame)
    }
}

mod encode {
    use crate::protocol;
    use crate::protocol::contract::{COMMAND_BYTE_OFFSET, START_BYTE};
    use std::marker::PhantomData;

    pub struct StartByteEncoding;

    pub struct CommandByteEncoding;

    pub struct LengthBytesEncoding;

    pub struct PayloadBytesEncoding;

    pub struct CrcBytesEncoding;

    pub struct EndEncoding;

    /// Build the frame, step by step, enforced by the type system
    #[derive(Debug)]
    pub struct EncodeFrameBuilder<T> {
        buffer: Vec<u8>,
        _maker: PhantomData<T>,
    }

    impl EncodeFrameBuilder<StartByteEncoding> {
        pub fn new(capacity: usize) -> EncodeFrameBuilder<StartByteEncoding> {
            EncodeFrameBuilder {
                buffer: Vec::with_capacity(capacity),
                _maker: PhantomData,
            }
        }

        pub fn encode_start_byte(self) -> EncodeFrameBuilder<CommandByteEncoding> {
            let mut buffer = self.buffer;
            buffer.push(START_BYTE);

            EncodeFrameBuilder {
                buffer,
                _maker: PhantomData,
            }
        }
    }

    impl EncodeFrameBuilder<CommandByteEncoding> {
        pub fn encode_command(self, command: u8) -> EncodeFrameBuilder<LengthBytesEncoding> {
            let mut buffer = self.buffer;
            buffer.push(command);

            EncodeFrameBuilder {
                buffer,
                _maker: PhantomData,
            }
        }
    }

    impl EncodeFrameBuilder<LengthBytesEncoding> {
        /// `length` is the size of the payload alone, the command is not counted.
        /// The caller has already checked it against MAX_PAYLOAD_SIZE.
        pub fn encode_length(self, length: u16) -> EncodeFrameBuilder<PayloadBytesEncoding> {
            let mut buffer = self.buffer;

            // u16, little endian: low byte first
            buffer.extend_from_slice(&length.to_le_bytes());

            EncodeFrameBuilder {
                buffer,
                _maker: PhantomData,
            }
        }
    }

    impl EncodeFrameBuilder<PayloadBytesEncoding> {
        pub fn encode_payload(self, payload: &[u8]) -> EncodeFrameBuilder<CrcBytesEncoding> {
            let mut buffer = self.buffer;
            buffer.extend_from_slice(payload);

            EncodeFrameBuilder {
                buffer,
                _maker: PhantomData,
            }
        }
    }

    impl EncodeFrameBuilder<CrcBytesEncoding> {
        pub fn encode_crc(self) -> EncodeFrameBuilder<EndEncoding> {
            let mut buffer = self.buffer;

            // per contract the CRC covers command, length and payload, not the start byte
            let crc = protocol::contract::calc_crc32(&buffer[COMMAND_BYTE_OFFSET..]);

            // 32 bits, little endian: the device rebuilds it the same way
            buffer.extend_from_slice(&crc.to_le_bytes());

            EncodeFrameBuilder {
                buffer,
                _maker: PhantomData,
            }
        }
    }

    impl EncodeFrameBuilder<EndEncoding> {
        pub fn build(self) -> Vec<u8> {
            self.buffer
        }
    }
}

mod decode {
    use crate::protocol;
    use crate::protocol::ProtocolError;
    use crate::protocol::Reply;
    use crate::protocol::contract::{
        COMMAND_BYTE_OFFSET, CRC_SIZE, HEADER_SIZE, LENGTH_BYTE_OFFSET, MAX_PAYLOAD_SIZE,
        REPLY_BYTE, ReplyStatus, START_BYTE, START_BYTE_OFFSET, TOTAL_SIZE,
    };
    use std::marker::PhantomData;

    pub struct StartByteDecoding;

    pub struct LengthBytesDecoding;

    pub struct CrcBytesDecoding;

    pub struct CommandResultByteDecoding;

    pub struct ReplyStatusByteDecoding;

    pub struct EndDecoding;

    /// Check the frame, step by step, enforced by the type system. It holds the one slice that
    /// is being checked, so no step can be given different bytes than the one before it.
    #[derive(Debug)]
    pub struct DecodeFrameBuilder<'a, T> {
        rx_buffer: &'a [u8],
        _maker: PhantomData<T>,
    }

    impl<'a, T> DecodeFrameBuilder<'a, T> {
        fn next<N>(self) -> DecodeFrameBuilder<'a, N> {
            DecodeFrameBuilder {
                rx_buffer: self.rx_buffer,
                _maker: PhantomData,
            }
        }
    }

    impl<'a> DecodeFrameBuilder<'a, StartByteDecoding> {
        pub fn new(rx_buffer: &'a [u8]) -> Result<Self, ProtocolError> {
            // start + command + length + at least the status byte + crc
            if rx_buffer.len() < HEADER_SIZE + 1 + CRC_SIZE {
                return Err(ProtocolError::BadReply(format!(
                    "frame too short: {} bytes",
                    rx_buffer.len()
                )));
            }

            if rx_buffer.len() > TOTAL_SIZE {
                return Err(ProtocolError::BadReply(format!(
                    "frame over {} bytes: got {}",
                    TOTAL_SIZE,
                    rx_buffer.len()
                )));
            }

            Ok(DecodeFrameBuilder {
                rx_buffer,
                _maker: PhantomData,
            })
        }

        pub fn decode_start_byte(
            self,
        ) -> Result<DecodeFrameBuilder<'a, LengthBytesDecoding>, ProtocolError> {
            if self.rx_buffer[START_BYTE_OFFSET] != START_BYTE {
                return Err(ProtocolError::BadReply("missing start byte".to_string()));
            }

            Ok(self.next())
        }
    }

    impl<'a> DecodeFrameBuilder<'a, LengthBytesDecoding> {
        /// The length field has to be sane and has to match the bytes we were given
        pub fn decode_length(
            self,
        ) -> Result<DecodeFrameBuilder<'a, CrcBytesDecoding>, ProtocolError> {
            let rx = self.rx_buffer;
            let length =
                u16::from_le_bytes([rx[LENGTH_BYTE_OFFSET], rx[LENGTH_BYTE_OFFSET + 1]]) as usize;

            // a reply always has its status byte, so the length is never 0
            if length == 0 || length > MAX_PAYLOAD_SIZE {
                return Err(ProtocolError::BadReply(format!("invalid length {length}")));
            }

            if rx.len() != HEADER_SIZE + length + CRC_SIZE {
                return Err(ProtocolError::BadReply(format!(
                    "length field says {length}, frame is {} bytes",
                    rx.len()
                )));
            }

            Ok(self.next())
        }
    }

    impl<'a> DecodeFrameBuilder<'a, CrcBytesDecoding> {
        pub fn decode_crc(
            self,
        ) -> Result<DecodeFrameBuilder<'a, CommandResultByteDecoding>, ProtocolError> {
            let rx = self.rx_buffer;
            let at = rx.len() - CRC_SIZE;

            let received = u32::from_le_bytes([rx[at], rx[at + 1], rx[at + 2], rx[at + 3]]);

            // covers command, length, status and data, not the start byte
            if received != protocol::contract::calc_crc32(&rx[COMMAND_BYTE_OFFSET..at]) {
                return Err(ProtocolError::BadReply("crc mismatch".to_string()));
            }

            Ok(self.next())
        }
    }

    impl<'a> DecodeFrameBuilder<'a, CommandResultByteDecoding> {
        /// This is CMD | REPLY_BYTE: a request echoed back is not a reply
        pub fn decode_command_reply_byte(
            self,
        ) -> Result<DecodeFrameBuilder<'a, ReplyStatusByteDecoding>, ProtocolError> {
            let byte = self.rx_buffer[COMMAND_BYTE_OFFSET];

            if byte & REPLY_BYTE == 0 {
                return Err(ProtocolError::BadReply(format!(
                    "0x{byte:02X} is not a reply"
                )));
            }

            Ok(self.next())
        }
    }

    impl<'a> DecodeFrameBuilder<'a, ReplyStatusByteDecoding> {
        pub fn decode_reply_status_byte(
            self,
        ) -> Result<DecodeFrameBuilder<'a, EndDecoding>, ProtocolError> {
            let status = self.rx_buffer[HEADER_SIZE];

            ReplyStatus::try_from(status)
                .map_err(|_| ProtocolError::BadReply(format!("unknown status {status}")))?;

            Ok(self.next())
        }
    }

    impl DecodeFrameBuilder<'_, EndDecoding> {
        /// Every byte of the frame has been checked by now, so this only picks the parts out
        pub fn build(self) -> Reply {
            let rx = self.rx_buffer;
            let status = ReplyStatus::try_from(rx[HEADER_SIZE])
                .expect("decode_reply_status_byte checked the status");

            Reply {
                cmd: rx[COMMAND_BYTE_OFFSET] & !REPLY_BYTE,
                status,
                data: rx[HEADER_SIZE + 1..rx.len() - CRC_SIZE].to_vec(),
            }
        }
    }
}

#[cfg(test)]
mod tests {

    mod helper {
        use crate::protocol::framer::{Framer, UartFramer};

        // HELLO reply: version 1, max payload 512. All vectors computed with python zlib.
        pub const HELLO_REPLY: [u8; 12] = [
            0xA5, 0x81, 0x04, 0x00, 0x00, 0x01, 0x00, 0x02, 0x35, 0x77, 0x50, 0xC7,
        ];

        /// The bytes `UartFramer` puts on the wire for this request (command byte, then payload)
        pub fn encoded(request: &[u8]) -> Vec<u8> {
            UartFramer.encode(request).unwrap()
        }
    }

    mod encode {
        use super::helper::*;
        use crate::protocol;
        use crate::protocol::ProtocolError;
        use crate::protocol::framer::{Framer, UartFramer};

        #[test]
        fn should_have_no_payload_when_request_is_hello() {
            let request = [0x01];

            let frame = encoded(&request);

            assert_eq!(frame, [0xA5, 0x01, 0x00, 0x00, 0x25, 0xB3, 0x83, 0xFE]);
        }

        #[test]
        fn should_have_no_payload_when_request_is_erase() {
            let request = [0x02];

            let frame = encoded(&request);

            assert_eq!(frame, [0xA5, 0x02, 0x00, 0x00, 0x7C, 0x0D, 0xC5, 0xFC]);
        }

        #[test]
        fn should_have_no_payload_when_request_is_finish() {
            let request = [0x04];

            let frame = encoded(&request);

            assert_eq!(frame, [0xA5, 0x04, 0x00, 0x00, 0xCE, 0x71, 0x48, 0xF8]);
        }

        #[test]
        fn should_have_no_payload_when_request_is_boot() {
            let request = [0x05];

            let frame = encoded(&request);

            assert_eq!(frame, [0xA5, 0x05, 0x00, 0x00, 0xF9, 0x1B, 0x8A, 0xF9]);
        }

        #[test]
        fn should_carry_the_payload_once_when_request_is_write() {
            let request = [0x03, 0x34, 0x12, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF];

            let frame = encoded(&request);

            assert_eq!(
                frame,
                [
                    0xA5, 0x03, 0x08, 0x00, 0x34, 0x12, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF, 0x3F,
                    0x3B, 0xAC, 0x4D
                ]
            );
        }

        #[test]
        fn should_use_both_length_bytes_when_payload_is_300_bytes() {
            let mut request = vec![0x03];
            request.extend(std::iter::repeat_n(0xAB, 300));

            let frame = encoded(&request);
            let length_bytes = &frame[2..4];

            assert_eq!(frame.len(), 4 + 300 + 4);
            assert_eq!(length_bytes, [0x2C, 0x01]); // 300 = 0x012C, little endian
        }

        #[test]
        fn should_cover_everything_but_the_start_byte_with_the_crc_when_encoding() {
            let request = [0x03, 1, 2, 3, 4];

            let frame = encoded(&request);
            let (body, crc) = frame.split_at(frame.len() - 4);
            let expected = protocol::contract::calc_crc32(&body[1..]);

            assert_eq!(crc, expected.to_le_bytes());
        }

        #[test]
        fn should_succeed_when_payload_is_the_max_size() {
            let mut request = vec![0x03];
            request.extend(std::iter::repeat_n(
                0u8,
                protocol::contract::MAX_PAYLOAD_SIZE,
            ));

            let frame = encoded(&request);

            assert_eq!(frame.len(), protocol::contract::TOTAL_SIZE);
        }

        #[test]
        fn should_fail_when_payload_is_over_the_max_size() {
            let mut request = vec![0x03];
            request.extend(std::iter::repeat_n(
                0u8,
                protocol::contract::MAX_PAYLOAD_SIZE + 1,
            ));

            let result = UartFramer.encode(&request);

            assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
        }

        #[test]
        fn should_fail_when_request_is_empty() {
            let request: [u8; 0] = [];

            let result = UartFramer.encode(&request);

            assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
        }
    }

    mod decode {
        use super::helper::*;
        use crate::protocol::ProtocolError;
        use crate::protocol::contract::ReplyStatus;
        use crate::protocol::framer::{Framer, UartFramer};
        use test_utils::framer::helper::damaged;
        use test_utils::wire;

        #[test]
        fn should_return_command_status_and_data_when_frame_is_valid() {
            let reply = UartFramer.decode(&HELLO_REPLY).unwrap();

            assert_eq!(reply.cmd, 0x01);
            assert_eq!(reply.status, ReplyStatus::OK);
            assert_eq!(reply.data, vec![0x01, 0x00, 0x02]);
        }

        #[test]
        fn should_return_the_status_when_reply_is_a_refusal() {
            // BAD_CRC (1) reply to a WRITE, no data
            let bytes = wire::sealed(&[0xA5, 0x83, 0x01, 0x00, 0x01]);

            let reply = UartFramer.decode(&bytes).unwrap();

            assert_eq!(reply.status, ReplyStatus::BadCrc);
            assert!(reply.data.is_empty());
        }

        #[test]
        fn should_return_every_status_when_reply_carries_it() {
            let statuses = [
                (0x00, ReplyStatus::OK),
                (0x01, ReplyStatus::BadCrc),
                (0x02, ReplyStatus::BadLength),
                (0x03, ReplyStatus::BadCommand),
                (0x04, ReplyStatus::HandlerFailed),
                (0x05, ReplyStatus::NotReady),
            ];

            for (code, expected) in statuses {
                let bytes = wire::sealed(&[0xA5, 0x81, 0x01, 0x00, code]);

                let reply = UartFramer.decode(&bytes).unwrap();

                assert_eq!(reply.status, expected, "status {code}");
            }
        }

        #[test]
        fn should_return_all_the_data_when_reply_has_the_largest_length() {
            // length 512: the status byte and 511 bytes of data
            let mut body = vec![0xA5, 0x81, 0x00, 0x02, 0x00];
            body.extend(std::iter::repeat_n(0x5A, 511));
            let bytes = wire::sealed(&body);

            let reply = UartFramer.decode(&bytes).unwrap();

            assert_eq!(reply.data.len(), 511);
        }

        #[test]
        fn should_fail_when_length_is_over_the_max_payload_and_crc_is_valid() {
            // length 513: one byte more than the bootloader ever sends
            let mut body = vec![0xA5, 0x81, 0x01, 0x02, 0x00];
            body.extend(std::iter::repeat_n(0x5A, 512));
            let bytes = wire::sealed(&body);

            let result = UartFramer.decode(&bytes);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_frame_is_cut_at_any_length() {
            for len in 0..HELLO_REPLY.len() {
                let bytes = &HELLO_REPLY[..len];

                let result = UartFramer.decode(bytes);

                assert!(result.is_err(), "{len} bytes");
            }
        }

        #[test]
        fn should_fail_when_any_single_byte_is_damaged() {
            for i in 0..HELLO_REPLY.len() {
                let bytes = damaged(&HELLO_REPLY, i);

                let result = UartFramer.decode(&bytes);

                assert!(result.is_err(), "byte {i}");
            }
        }

        #[test]
        fn should_fail_when_frame_is_empty() {
            let bytes: [u8; 0] = [];

            let result = UartFramer.decode(&bytes);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_the_last_byte_is_missing() {
            let bytes = &HELLO_REPLY[..HELLO_REPLY.len() - 1];

            let result = UartFramer.decode(bytes);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_there_is_an_extra_byte() {
            let mut bytes = HELLO_REPLY.to_vec();
            bytes.push(0);

            let result = UartFramer.decode(&bytes);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_frame_is_a_request() {
            let request = [0x01];
            let bytes = encoded(&request);

            let result = UartFramer.decode(&bytes);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_reply_bit_is_missing_and_crc_is_valid() {
            // command 0x01, not 0x81, with a status byte
            let bytes = wire::sealed(&[0xA5, 0x01, 0x01, 0x00, 0x00]);

            let result = UartFramer.decode(&bytes);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_length_does_not_match_the_size_and_crc_is_valid() {
            // the length field says 1 (just the status), but 3 more bytes follow
            let bytes = wire::sealed(&[0xA5, 0x81, 0x01, 0x00, 0x00, 0xAA, 0xBB, 0xCC]);

            let result = UartFramer.decode(&bytes);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_status_is_unknown_and_crc_is_valid() {
            let bytes = wire::sealed(&[0xA5, 0x81, 0x01, 0x00, 0x09]);

            let result = UartFramer.decode(&bytes);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_length_is_zero_and_crc_is_valid() {
            let bytes = wire::sealed(&[0xA5, 0x81, 0x00, 0x00, 0x00]);

            let result = UartFramer.decode(&bytes);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }
    }

    mod read_frame {
        use super::helper::*;
        use crate::protocol::ProtocolError;
        use crate::protocol::framer::{Framer, UartFramer};
        use test_utils::framer::helper::preceded_by;
        use test_utils::transport::helper::with_incoming;

        #[test]
        fn should_return_one_frame_and_leave_the_rest_when_more_bytes_follow() {
            let mut stream = HELLO_REPLY.to_vec();
            stream.extend([0x11, 0x22]);
            let transport = with_incoming(&stream);

            let frame = UartFramer.read_frame(&transport).unwrap();
            let left_over = transport.pending();

            assert_eq!(frame, HELLO_REPLY);
            assert_eq!(left_over, 2);
        }

        #[test]
        fn should_skip_the_noise_when_bytes_come_before_the_start_byte() {
            let stream = preceded_by(b"app says hi\r\n", &HELLO_REPLY);
            let transport = with_incoming(&stream);

            let frame = UartFramer.read_frame(&transport).unwrap();

            assert_eq!(frame, HELLO_REPLY);
        }

        #[test]
        fn should_fail_without_waiting_for_the_body_when_length_is_over_the_max_payload() {
            let stream = [0xA5, 0x81, 0xFF, 0xFF];
            let transport = with_incoming(&stream);

            let result = UartFramer.read_frame(&transport);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_no_start_byte_comes_within_the_skip_limit() {
            // an app that prints forever: this is not a timeout, the bytes keep coming
            let stream = vec![b'x'; 5000];
            let transport = with_incoming(&stream);

            let result = UartFramer.read_frame(&transport);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_time_out_when_frame_is_incomplete() {
            let stream = &HELLO_REPLY[..6];
            let transport = with_incoming(stream);

            let result = UartFramer.read_frame(&transport);

            assert!(matches!(result, Err(ProtocolError::Timeout)));
        }

        #[test]
        fn should_time_out_when_nothing_arrives() {
            let transport = with_incoming(&[]);

            let result = UartFramer.read_frame(&transport);

            assert!(matches!(result, Err(ProtocolError::Timeout)));
        }
    }
}
