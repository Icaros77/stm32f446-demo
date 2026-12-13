use crate::peripherals::{BaudRate, Uart};
use crate::protocol::ProtocolError;
use crate::protocol::Reply;
use crate::protocol::contract::WireCommand;
use crate::protocol::framer::{Framer, UartFramer};
use crate::transport::{Transport, TransportUart};
use contracts::contract::Refusal;
use std::time::Duration;

pub(crate) struct Protocol<T: Transport, F: Framer> {
    transport: T,
    framer: F,
}

impl<T: Transport, F: Framer> Protocol<T, F> {
    pub fn new(transport: T, framer: F) -> Self {
        Self { transport, framer }
    }

    #[cfg(test)]
    pub fn transport(&self) -> &T {
        &self.transport
    }

    /// Timeout of every following read (the erase answers only after seconds)
    pub fn set_timeout(&self, timeout: Duration) -> Result<(), ProtocolError> {
        Ok(self.transport.set_timeout(timeout)?)
    }

    /// Drop whatever has been received and not read (before a request that is sent raw)
    pub fn clear_input(&self) -> Result<(), ProtocolError> {
        Ok(self.transport.clear_input()?)
    }

    /// The bytes of a request as they go on the wire, for the caller that wants to damage
    /// or cut them before sending them raw
    pub fn encode_request(&self, cmd: u8, payload: &[u8]) -> Result<Vec<u8>, ProtocolError> {
        // the framer takes the command byte followed by its payload
        let mut request = Vec::with_capacity(1 + payload.len());
        request.push(cmd);
        request.extend_from_slice(payload);

        self.framer.encode(&request)
    }

    /// Write bytes as they are and do not wait for an answer
    pub fn send_raw(&mut self, bytes: &[u8]) -> Result<(), ProtocolError> {
        self.transport.write_all(bytes)?;
        self.transport.flush()?;
        Ok(())
    }

    /// Read one reply: the framer takes the frame off the transport, then checks it
    pub fn read_reply(&mut self) -> Result<Reply, ProtocolError> {
        let raw = self.framer.read_frame(&self.transport)?;

        self.framer.decode(&raw)
    }

    /// Send one request and read its reply. A status other than OK is NOT an error here,
    /// the caller gets the reply (the self-test needs to look at refusals).
    pub fn transact(&mut self, cmd: u8, payload: &[u8]) -> Result<Reply, ProtocolError> {
        let frame = self.encode_request(cmd, payload)?;

        // A late reply to an earlier request must not be taken for this one's
        self.transport.clear_input()?;

        self.send_raw(&frame)?;

        let reply = self.read_reply()?;

        if reply.cmd != cmd {
            return Err(ProtocolError::BadReply(format!(
                "the reply answers command 0x{:02X}, we sent 0x{:02X}",
                reply.cmd, cmd
            )));
        }

        Ok(reply)
    }

    /// Send a request that the bootloader must accept: returns the data of the reply,
    /// or the error for the status it reported.
    pub fn request(&mut self, cmd: WireCommand, payload: &[u8]) -> Result<Vec<u8>, ProtocolError> {
        let reply = self.transact(cmd as u8, payload)?;

        // OK is the only status that is not a refusal
        if let Ok(refusal) = Refusal::try_from(reply.status) {
            return Err(ProtocolError::Refused(refusal));
        }

        Ok(reply.data)
    }
}

impl Protocol<TransportUart, UartFramer> {
    pub fn with_uart(port: &str, baud: BaudRate, timeout: Duration) -> Result<Self, ProtocolError> {
        let uart = Uart::from_path(port, baud, timeout)
            .map_err(|e| ProtocolError::Transport(format!("cannot open {port}: {e}")))?;

        Ok(Self::new(TransportUart::new(uart), UartFramer))
    }
}

#[cfg(test)]
mod tests {

    mod helper {
        use crate::protocol::Protocol;
        use test_utils::framer::mocks::LocalFramer;
        use test_utils::transport::mocks::LocalTransport;

        pub fn protocol() -> Protocol<LocalTransport, LocalFramer> {
            protocol_with(LocalFramer::Lenient)
        }

        pub fn protocol_with(framer: LocalFramer) -> Protocol<LocalTransport, LocalFramer> {
            let transport = LocalTransport::scripted();

            Protocol::new(transport, framer)
        }
    }

    mod request {
        use super::helper::*;
        use crate::protocol::contract::MAX_PAYLOAD_SIZE;
        use crate::protocol::{ProtocolError, Refusal, WireCommand};
        use test_utils::framer::mocks::LocalFramer;
        use test_utils::transport::helper::queue_reply;
        use test_utils::wire;

        #[test]
        fn should_send_the_exact_frame_and_return_the_data_when_request_is_hello() {
            let mut p = protocol();
            queue_reply(p.transport(), 0x01, 0x00, &[1, 0, 2]);

            let data = p.request(WireCommand::Hello, &[]).unwrap();
            let written = p.transport().written();
            let expected = wire::request(0x01, &[]);

            assert_eq!(written, expected);
            assert_eq!(data, vec![1, 0, 2]);
        }

        #[test]
        fn should_clear_the_input_before_sending_when_a_stale_reply_is_waiting() {
            let mut p = protocol();
            let stale = wire::reply(0x02, 0x00, &[]);
            p.transport().stale(&stale);
            queue_reply(p.transport(), 0x01, 0x00, &[1, 0, 2]);

            let data = p.request(WireCommand::Hello, &[]).unwrap();
            let clears = p.transport().clears();

            assert_eq!(clears, 1);
            assert_eq!(data, vec![1, 0, 2]);
        }

        #[test]
        fn should_fail_with_bad_crc_when_bootloader_reports_bad_crc() {
            let mut p = protocol();
            queue_reply(p.transport(), 0x01, 0x01, &[]);

            let result = p.request(WireCommand::Hello, &[]);

            assert!(matches!(
                result,
                Err(ProtocolError::Refused(Refusal::BadCrc))
            ));
        }

        #[test]
        fn should_fail_with_not_ready_when_bootloader_reports_not_ready() {
            let mut p = protocol();
            queue_reply(p.transport(), 0x05, 0x05, &[]);

            let result = p.request(WireCommand::Boot, &[]);

            assert!(matches!(
                result,
                Err(ProtocolError::Refused(Refusal::NotReady))
            ));
        }

        #[test]
        fn should_fail_with_the_matching_refusal_when_bootloader_reports_each_error_status() {
            let statuses = [
                (1, Refusal::BadCrc),
                (2, Refusal::BadLength),
                (3, Refusal::BadCommand),
                (4, Refusal::HandlerFailed),
                (5, Refusal::NotReady),
            ];

            for (code, expected) in statuses {
                let mut p = protocol();
                queue_reply(p.transport(), WireCommand::Hello as u8, code, &[]);

                let result = p.request(WireCommand::Hello, &[]);

                assert!(
                    matches!(result, Err(ProtocolError::Refused(r)) if r == expected),
                    "status {code}"
                );
            }
        }

        #[test]
        fn should_fail_when_reply_answers_another_command() {
            let mut p = protocol();
            queue_reply(p.transport(), WireCommand::Erase as u8, 0x00, &[]);

            let result = p.request(WireCommand::Hello, &[]);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_the_framer_refuses_the_reply() {
            let mut p = protocol_with(LocalFramer::FailsToDecode);
            queue_reply(p.transport(), 0x01, 0x00, &[1, 0, 2]);

            let result = p.request(WireCommand::Hello, &[]);

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_time_out_when_nobody_answers() {
            let mut p = protocol();

            let result = p.request(WireCommand::Hello, &[]);

            assert!(matches!(result, Err(ProtocolError::Timeout)));
        }

        #[test]
        fn should_time_out_when_reply_is_cut_short_at_any_length() {
            let reply = wire::reply(0x01, 0x00, &[1, 0, 2]);

            for len in 1..reply.len() {
                let mut p = protocol();
                p.transport().reply_with(&reply[..len]);

                let result = p.request(WireCommand::Hello, &[]);

                assert!(matches!(result, Err(ProtocolError::Timeout)), "{len} bytes");
            }
        }

        #[test]
        fn should_complete_the_write_when_the_port_takes_only_a_few_bytes_per_call() {
            let mut p = protocol();
            p.transport().limit_writes(3);
            queue_reply(p.transport(), 0x01, 0x00, &[1, 0, 2]);

            p.request(WireCommand::Hello, &[]).unwrap();
            let written = p.transport().written();
            let expected = wire::request(0x01, &[]);

            assert_eq!(written, expected);
        }

        #[test]
        fn should_fail_when_the_port_takes_no_bytes() {
            let mut p = protocol();
            p.transport().limit_writes(0);

            let result = p.request(WireCommand::Hello, &[]);

            assert!(matches!(result, Err(ProtocolError::Transport(_))));
        }

        #[test]
        fn should_fail_before_writing_anything_when_payload_is_over_the_maximum() {
            let mut p = protocol();
            let payload = vec![0u8; MAX_PAYLOAD_SIZE + 1];

            let result = p.request(WireCommand::Write, &payload);
            let written = p.transport().written();

            assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
            assert!(written.is_empty());
        }
    }

    mod transact {
        use super::helper::*;
        use crate::protocol::{ReplyStatus, WireCommand};
        use test_utils::transport::helper::queue_reply;

        #[test]
        fn should_return_the_refusal_when_the_status_is_not_ok() {
            let mut p = protocol();
            queue_reply(p.transport(), 0x01, 0x01, &[]);

            let reply = p.transact(WireCommand::Hello as u8, &[]).unwrap();

            assert_eq!(reply.status, ReplyStatus::BadCrc);
        }
    }

    mod read_reply {
        use super::helper::*;
        use crate::protocol::{ProtocolError, ReplyStatus};
        use test_utils::framer::mocks::LocalFramer;
        use test_utils::wire;

        #[test]
        fn should_return_command_status_and_data_when_reply_is_valid() {
            let mut p = protocol();
            let reply = wire::reply(0x01, 0x00, &[1, 0, 2]);
            p.transport().stale(&reply);

            let reply = p.read_reply().unwrap();

            assert_eq!(reply.cmd, 0x01);
            assert_eq!(reply.status, ReplyStatus::OK);
            assert_eq!(reply.data, vec![1, 0, 2]);
        }

        #[test]
        fn should_fail_when_the_framer_refuses_the_frame() {
            let mut p = protocol_with(LocalFramer::FailsToDecode);
            let reply = wire::reply(0x01, 0x00, &[1, 0, 2]);
            p.transport().stale(&reply);

            let result = p.read_reply();

            assert!(matches!(result, Err(ProtocolError::BadReply(_))));
        }

        #[test]
        fn should_fail_when_the_framer_cannot_read_the_frame() {
            let mut p = protocol_with(LocalFramer::FailsToRead);

            let result = p.read_reply();

            assert!(matches!(result, Err(ProtocolError::Timeout)));
        }
    }

    mod encode_request {
        use super::helper::*;
        use crate::protocol::contract::MAX_PAYLOAD_SIZE;
        use crate::protocol::{ProtocolError, WireCommand};
        use test_utils::wire;

        #[test]
        fn should_return_the_frame_of_the_framer_when_request_is_hello() {
            let p = protocol();

            let frame = p.encode_request(WireCommand::Hello as u8, &[]).unwrap();
            let expected = wire::request(0x01, &[]);

            assert_eq!(frame, expected);
        }

        #[test]
        fn should_fail_when_payload_is_over_the_maximum() {
            let p = protocol();
            let payload = vec![0u8; MAX_PAYLOAD_SIZE + 1];

            let result = p.encode_request(WireCommand::Write as u8, &payload);

            assert!(matches!(result, Err(ProtocolError::InvalidRequest(_))));
        }
    }

    mod send_raw {
        use super::helper::*;

        #[test]
        fn should_write_exactly_these_bytes() {
            let mut p = protocol();

            p.send_raw(&[0xA5, 0x03, 0x10]).unwrap();
            let written = p.transport().written();

            assert_eq!(written, vec![0xA5, 0x03, 0x10]);
        }
    }

    mod display {
        use crate::protocol::ProtocolError;

        #[test]
        fn should_not_give_advice_about_the_board_when_the_error_is_a_timeout() {
            let text = ProtocolError::Timeout.to_string();

            assert!(!text.contains("button"));
            assert!(!text.contains("bootloader"));
        }
    }

    mod set_timeout {
        use super::helper::*;
        use std::time::Duration;

        #[test]
        fn should_pass_the_timeout_to_the_port() {
            let p = protocol();
            let timeout = Duration::from_secs(60);

            p.set_timeout(timeout).unwrap();
            let timeouts = p.transport().timeouts();

            assert_eq!(timeouts, vec![timeout]);
        }
    }
}
