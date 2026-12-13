//! Stand-ins for the framer, so that an Op or the protocol can run without the wire format of a
//! real framer:
//!
//! * `LocalFramer`: lays frames out and reads them but checks nothing
//! * `MockFramer`: a `mockall` mock of the trait. The test sets what it expects and what it
//!   answers; the assertions are the test's.
//!
//! The trait is in the `contracts` crate. Nothing in here asserts.

use contracts::contract::{
    COMMAND_BYTE_OFFSET, CRC_SIZE, HEADER_SIZE, LENGTH_BYTE_OFFSET, MAX_PAYLOAD_SIZE, REPLY_BYTE,
    ReplyStatus, TOTAL_SIZE,
};
use contracts::error::ProtocolError;
use contracts::framer::Framer;
use contracts::message::Reply;
use contracts::transport::Transport;

/// A framer for tests of the layers above it: the frames have the layout of the wire (and the
/// right crc), but nothing is checked on the way in: no crc, no search for the start byte.
#[derive(Debug, Copy, Clone)]
pub enum LocalFramer {
    /// Lays the frames out, reads them by their length and checks only that they are whole
    Lenient,
    /// `encode` always refuses; the rest works like `Lenient`
    FailsToEncode,
    /// `read_frame` always times out; the rest works like `Lenient`
    FailsToRead,
    /// `decode` always says the frame is invalid; the rest works like `Lenient`
    FailsToDecode,
}

impl Framer for LocalFramer {
    fn encode(&self, request: &[u8]) -> Result<Vec<u8>, ProtocolError> {
        if let LocalFramer::FailsToEncode = self {
            return Err(ProtocolError::InvalidRequest(
                "the local framer is set to fail".to_string(),
            ));
        }

        let (&command, payload) = request.split_first().ok_or(ProtocolError::InvalidRequest(
            "a request needs at least its command byte".to_string(),
        ))?;

        if payload.len() > MAX_PAYLOAD_SIZE {
            return Err(ProtocolError::InvalidRequest(format!(
                "payload of {} bytes",
                payload.len()
            )));
        }

        Ok(crate::wire::request(command, payload))
    }

    fn read_frame(&self, transport: &dyn Transport) -> Result<Vec<u8>, ProtocolError> {
        if let LocalFramer::FailsToRead = self {
            return Err(ProtocolError::Timeout);
        }

        let mut buffer = [0u8; TOTAL_SIZE];

        transport.read_exact(&mut buffer[..HEADER_SIZE])?;

        let length =
            u16::from_le_bytes([buffer[LENGTH_BYTE_OFFSET], buffer[LENGTH_BYTE_OFFSET + 1]])
                as usize;

        if length > MAX_PAYLOAD_SIZE {
            return Err(ProtocolError::BadReply(format!("invalid length {length}")));
        }

        let end = HEADER_SIZE + length + CRC_SIZE;

        transport.read_exact(&mut buffer[HEADER_SIZE..end])?;

        Ok(buffer[..end].to_vec())
    }

    fn decode(&self, data: &[u8]) -> Result<Reply, ProtocolError> {
        if let LocalFramer::FailsToDecode = self {
            return Err(ProtocolError::BadReply(
                "the local framer is set to fail".to_string(),
            ));
        }

        // start + command + length + the status byte + crc
        if data.len() < HEADER_SIZE + 1 + CRC_SIZE {
            return Err(ProtocolError::BadReply(format!(
                "frame too short: {} bytes",
                data.len()
            )));
        }

        let status = ReplyStatus::try_from(data[HEADER_SIZE]).map_err(|_| {
            ProtocolError::BadReply(format!("unknown status {}", data[HEADER_SIZE]))
        })?;

        Ok(Reply {
            cmd: data[COMMAND_BYTE_OFFSET] & !REPLY_BYTE,
            status,
            data: data[HEADER_SIZE + 1..data.len() - CRC_SIZE].to_vec(),
        })
    }
}

mockall::mock! {
    pub Framer {}

    impl Framer for Framer {
        fn encode(&self, request: &[u8]) -> Result<Vec<u8>, ProtocolError>;
        fn read_frame<'a>(&self, transport: &'a dyn Transport) -> Result<Vec<u8>, ProtocolError>;
        fn decode(&self, data: &[u8]) -> Result<Reply, ProtocolError>;
    }
}

#[cfg(test)]
mod tests {

    mod local_framer {
        mod encode {
            use crate::framer::mocks::LocalFramer;
            use crate::wire;
            use contracts::error::ProtocolError;
            use contracts::framer::Framer;

            #[test]
            fn should_lay_the_frame_out_like_the_wire_when_request_has_a_payload() {
                let request = [0x03, 0xDE, 0xAD];

                let bytes = LocalFramer::Lenient.encode(&request).unwrap();
                let expected = wire::request(0x03, &[0xDE, 0xAD]);

                assert_eq!(bytes, expected);
            }

            #[test]
            fn should_fail_when_request_is_empty() {
                let request: [u8; 0] = [];

                let result = LocalFramer::Lenient.encode(&request);

                assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
            }

            #[test]
            fn should_fail_when_the_framer_is_set_to_fail_to_encode() {
                let request = [0x01];

                let result = LocalFramer::FailsToEncode.encode(&request);

                assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
            }
        }

        mod read_frame {
            use crate::framer::mocks::LocalFramer;
            use crate::transport::mocks::LocalTransport;
            use crate::wire::reply;
            use contracts::error::ProtocolError;
            use contracts::framer::Framer;

            #[test]
            fn should_return_one_frame_and_leave_the_rest_when_more_bytes_follow() {
                let mut stream = reply(1, 0, &[1, 0, 2]);
                stream.extend([0x11, 0x22]);
                let transport = LocalTransport::scripted();
                transport.stale(&stream);

                let frame = LocalFramer::Lenient.read_frame(&transport).unwrap();
                let left = transport.pending();

                assert_eq!(frame, reply(1, 0, &[1, 0, 2]));
                assert_eq!(left, 2);
            }

            #[test]
            fn should_fail_when_the_length_is_over_the_maximum() {
                let transport = LocalTransport::scripted();
                transport.stale(&[0xA5, 0x81, 0xFF, 0xFF]);

                let result = LocalFramer::Lenient.read_frame(&transport);

                assert!(matches!(result, Err(ProtocolError::BadReply(_))));
            }

            #[test]
            fn should_time_out_when_the_frame_is_incomplete() {
                let bytes = reply(1, 0, &[1, 0, 2]);
                let transport = LocalTransport::scripted();
                transport.stale(&bytes[..6]);

                let result = LocalFramer::Lenient.read_frame(&transport);

                assert!(matches!(result, Err(ProtocolError::Timeout)));
            }

            #[test]
            fn should_time_out_without_reading_when_the_framer_is_set_to_fail_to_read() {
                let transport = LocalTransport::scripted();
                transport.stale(&reply(1, 0, &[]));

                let result = LocalFramer::FailsToRead.read_frame(&transport);
                let left = transport.pending();

                assert!(matches!(result, Err(ProtocolError::Timeout)));
                assert_eq!(left, 9);
            }
        }

        mod decode {
            use crate::framer::mocks::LocalFramer;
            use crate::wire::reply;
            use contracts::contract::ReplyStatus;
            use contracts::error::ProtocolError;
            use contracts::framer::Framer;

            #[test]
            fn should_return_command_status_and_data_when_the_frame_is_whole() {
                let bytes = reply(1, 0, &[1, 0, 2]);

                let reply = LocalFramer::Lenient.decode(&bytes).unwrap();

                assert_eq!(reply.cmd, 1);
                assert_eq!(reply.status, ReplyStatus::OK);
                assert_eq!(reply.data, vec![1, 0, 2]);
            }

            #[test]
            fn should_not_look_at_the_crc_when_the_frame_is_whole() {
                let mut bytes = reply(1, 0, &[]);
                let last = bytes.len() - 1;
                bytes[last] = 0xFF;

                let result = LocalFramer::Lenient.decode(&bytes);

                assert!(result.is_ok());
            }

            #[test]
            fn should_fail_when_the_frame_is_too_short() {
                let bytes = [0xA5, 0x81, 0x01];

                let result = LocalFramer::Lenient.decode(&bytes);

                assert!(matches!(result, Err(ProtocolError::BadReply(_))));
            }

            #[test]
            fn should_fail_when_the_status_is_unknown() {
                let bytes = reply(1, 9, &[]);

                let result = LocalFramer::Lenient.decode(&bytes);

                assert!(matches!(result, Err(ProtocolError::BadReply(_))));
            }

            #[test]
            fn should_fail_when_the_framer_is_set_to_fail_to_decode() {
                let bytes = reply(1, 0, &[]);

                let result = LocalFramer::FailsToDecode.decode(&bytes);

                assert!(matches!(result, Err(ProtocolError::BadReply(_))));
            }
        }
    }

    mod mock_framer {
        use crate::framer::mocks::MockFramer;
        use crate::transport::mocks::LocalTransport;
        use contracts::error::ProtocolError;
        use contracts::framer::Framer;

        #[test]
        fn should_return_the_frame_the_test_set_when_encode_is_expected() {
            let mut framer = MockFramer::new();
            framer
                .expect_encode()
                .withf(|request| request == [0x01])
                .returning(|_| Ok(vec![0xA5, 0x01, 0, 0, 0, 0, 0, 0]));

            let bytes = framer.encode(&[0x01]).unwrap();

            assert_eq!(bytes[1], 0x01);
        }

        #[test]
        fn should_pass_the_transport_it_is_given_when_read_frame_is_expected() {
            let mut framer = MockFramer::new();
            framer.expect_read_frame().returning(|transport| {
                let mut buffer = [0u8; 2];
                transport.read_exact(&mut buffer)?;

                Ok(buffer.to_vec())
            });
            let transport = LocalTransport::scripted();
            transport.stale(&[7, 8]);

            let frame = framer.read_frame(&transport).unwrap();

            assert_eq!(frame, vec![7, 8]);
        }

        #[test]
        fn should_fail_the_way_the_test_set_when_decode_is_to_refuse() {
            let mut framer = MockFramer::new();
            framer
                .expect_decode()
                .returning(|_| Err(ProtocolError::BadReply("no".to_string())));

            let result = framer.decode(&[1, 2, 3]);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }
    }
}
