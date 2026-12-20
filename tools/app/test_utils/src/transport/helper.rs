//! Helpers for tests that use a `LocalTransport`. They set it up and look at what happened;
//! they do not assert, and they know nothing about any particular command or Op.

use crate::transport::mocks::LocalTransport;
use crate::wire;

/// A scripted transport that has these bytes waiting to be read
pub fn with_incoming(bytes: &[u8]) -> LocalTransport {
    let transport = LocalTransport::scripted();
    transport.stale(bytes);

    transport
}

/// A scripted transport that has these bytes to read once the input has been cleared
pub fn with_arriving(bytes: &[u8]) -> LocalTransport {
    let transport = LocalTransport::scripted();
    transport.arrive(bytes);

    transport
}

/// The next request that gets flushed is answered with a well-formed reply
pub fn queue_reply(transport: &LocalTransport, cmd: u8, status: u8, data: &[u8]) {
    let reply = wire::reply(cmd, status, data);

    transport.reply_with(&reply);
}

/// The next request that gets flushed is not answered at all
pub fn queue_silence(transport: &LocalTransport) {
    transport.reply_with(&[]);
}

/// `queue_reply` for each of `(cmd, status, data)`, in order
pub fn queue_replies(transport: &LocalTransport, replies: &[(u8, u8, &[u8])]) {
    for (cmd, status, data) in replies {
        queue_reply(transport, *cmd, *status, data);
    }
}

/// The (command, payload) of every request that was written, in order. The error says what is
/// wrong with the written bytes (the crc, a frame that stops short...).
pub fn requests_written(transport: &LocalTransport) -> Result<Vec<(u8, Vec<u8>)>, String> {
    let written = transport.written();

    wire::split_requests(&written)
}

/// Only the commands of `requests_written`
pub fn commands_written(transport: &LocalTransport) -> Result<Vec<u8>, String> {
    let requests = requests_written(transport)?;

    Ok(requests.iter().map(|(cmd, _)| *cmd).collect())
}

#[cfg(test)]
mod tests {

    mod with_incoming {
        use crate::transport::helper::with_incoming;

        #[test]
        fn should_have_the_bytes_waiting() {
            let transport = with_incoming(&[1, 2, 3]);

            let pending = transport.pending();

            assert_eq!(pending, 3);
        }

        #[test]
        fn should_have_nothing_waiting_when_no_bytes_are_given() {
            let transport = with_incoming(&[]);

            let pending = transport.pending();

            assert_eq!(pending, 0);
        }
    }

    mod queue_reply {
        use crate::transport::helper::queue_reply;
        use crate::transport::mocks::LocalTransport;
        use crate::wire;
        use contracts::transport::Transport;

        #[test]
        fn should_release_the_well_formed_reply_when_the_request_is_flushed() {
            let transport = LocalTransport::scripted();
            queue_reply(&transport, 0x01, 0x00, &[1, 0, 2]);

            transport.flush().unwrap();
            let mut buffer = [0u8; 12];
            transport.read_exact(&mut buffer).unwrap();

            assert_eq!(buffer.to_vec(), wire::reply(0x01, 0x00, &[1, 0, 2]));
        }
    }

    mod queue_silence {
        use crate::transport::helper::queue_silence;
        use crate::transport::mocks::LocalTransport;
        use contracts::transport::Transport;

        #[test]
        fn should_release_nothing_when_the_request_is_flushed() {
            let transport = LocalTransport::scripted();
            queue_silence(&transport);

            transport.flush().unwrap();
            let pending = transport.pending();

            assert_eq!(pending, 0);
        }
    }

    mod queue_replies {
        use crate::transport::helper::queue_replies;
        use crate::transport::mocks::LocalTransport;
        use contracts::transport::Transport;

        #[test]
        fn should_answer_the_requests_in_order() {
            let transport = LocalTransport::scripted();
            queue_replies(&transport, &[(0x01, 0x00, &[]), (0x02, 0x05, &[])]);

            transport.flush().unwrap();
            let mut first = [0u8; 9];
            transport.read_exact(&mut first).unwrap();
            transport.flush().unwrap();
            let mut second = [0u8; 9];
            transport.read_exact(&mut second).unwrap();

            assert_eq!(first[1], 0x81);
            assert_eq!(second[1], 0x82);
            assert_eq!(second[4], 0x05);
        }
    }

    mod requests_written {
        use crate::transport::helper::requests_written;
        use crate::transport::mocks::LocalTransport;
        use crate::wire;
        use contracts::transport::Transport;

        #[test]
        fn should_return_command_and_payload_of_every_request_when_several_were_written() {
            let transport = LocalTransport::scripted();
            transport.write_all(&wire::request(0x01, &[])).unwrap();
            transport.write_all(&wire::request(0x03, &[9, 8])).unwrap();

            let requests = requests_written(&transport).unwrap();

            assert_eq!(requests, vec![(0x01, vec![]), (0x03, vec![9, 8])]);
        }

        #[test]
        fn should_return_nothing_when_nothing_was_written() {
            let transport = LocalTransport::scripted();

            let requests = requests_written(&transport).unwrap();

            assert!(requests.is_empty());
        }

        #[test]
        fn should_fail_when_a_request_was_cut_short() {
            let transport = LocalTransport::scripted();
            transport.write_all(&[0xA5, 0x03, 0x10, 0x00]).unwrap();

            let result = requests_written(&transport);

            assert!(result.is_err());
        }
    }

    mod requests_written_with_local_framer {
        use crate::framer::mocks::LocalFramer;
        use crate::transport::helper::requests_written;
        use crate::transport::mocks::LocalTransport;
        use contracts::framer::Framer;
        use contracts::transport::Transport;

        #[test]
        fn should_read_back_what_the_local_framer_wrote() {
            let transport = LocalTransport::scripted();
            let frame = LocalFramer::Lenient.encode(&[0x03, 0xDE, 0xAD]).unwrap();
            transport.write_all(frame.as_ref()).unwrap();

            let requests = requests_written(&transport).unwrap();

            assert_eq!(requests, vec![(0x03, vec![0xDE, 0xAD])]);
        }
    }

    mod commands_written {
        use crate::transport::helper::commands_written;
        use crate::transport::mocks::LocalTransport;
        use crate::wire;
        use contracts::transport::Transport;

        #[test]
        fn should_return_only_the_commands_in_order() {
            let transport = LocalTransport::scripted();
            transport.write_all(&wire::request(0x01, &[])).unwrap();
            transport.write_all(&wire::request(0x03, &[9, 8])).unwrap();
            transport.write_all(&wire::request(0x04, &[])).unwrap();

            let commands = commands_written(&transport).unwrap();

            assert_eq!(commands, vec![0x01, 0x03, 0x04]);
        }
    }
}
