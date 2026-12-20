//! Stand-ins for the transport, so that an Op or the protocol can run without a serial port:
//!
//! * `LocalTransport`: a transport that lives in memory
//! * `MockTransport`: a `mockall` mock of the trait. The test sets what it expects and what it
//!   answers (`mock.expect_write().times(1).returning(...)`); the assertions are the test's.
//!
//! The trait is in the `contracts` crate. Nothing in here asserts.

use contracts::error::TransportError;
use contracts::transport::Transport;
use std::cell::{Cell, RefCell};
use std::collections::VecDeque;
use std::time::Duration;

/// What a local transport remembers and what it still has to say
#[derive(Debug, Default)]
pub struct Recording {
    /// bytes that can be read right now
    incoming: RefCell<VecDeque<u8>>,
    /// bytes that come in after the input was cleared (a stream that starts after the program did)
    arriving: RefCell<VecDeque<u8>>,
    /// one entry per flush: it becomes readable only once the request was flushed
    replies: RefCell<VecDeque<Vec<u8>>>,
    written: RefCell<Vec<u8>>,
    timeouts: RefCell<Vec<Duration>>,
    clears: Cell<u32>,
    /// most bytes `write` takes per call, None for all of them
    max_write: Cell<Option<usize>>,
}

/// A transport that lives in memory, so that an Op can run without a serial port.
#[derive(Debug)]
pub enum LocalTransport {
    /// Nobody answers: every read times out. Writes are accepted and recorded.
    Silent(Recording),
    /// Answers from a script (`reply_with`, `stale`) and records what is written.
    Scripted(Recording),
    /// The port is gone: every call fails with this description.
    Broken(String),
}

impl LocalTransport {
    pub fn silent() -> Self {
        LocalTransport::Silent(Recording::default())
    }

    pub fn scripted() -> Self {
        LocalTransport::Scripted(Recording::default())
    }

    pub fn broken(description: &str) -> Self {
        LocalTransport::Broken(description.to_string())
    }

    fn recording(&self) -> Option<&Recording> {
        match self {
            LocalTransport::Silent(recording) | LocalTransport::Scripted(recording) => {
                Some(recording)
            }
            LocalTransport::Broken(_) => None,
        }
    }

    /// The answer to the next request that gets flushed (call again for the one after)
    pub fn reply_with(&self, bytes: &[u8]) {
        if let Some(recording) = self.recording() {
            recording.replies.borrow_mut().push_back(bytes.to_vec());
        }
    }

    /// Bytes that were already waiting in the input buffer before the request
    pub fn stale(&self, bytes: &[u8]) {
        if let Some(recording) = self.recording() {
            recording
                .incoming
                .borrow_mut()
                .extend(bytes.iter().copied());
        }
    }

    /// Bytes that arrive after the next `clear_input`, as a stream does that is running while
    /// the program starts: whatever was waiting before is gone, these are not
    pub fn arrive(&self, bytes: &[u8]) {
        if let Some(recording) = self.recording() {
            recording
                .arriving
                .borrow_mut()
                .extend(bytes.iter().copied());
        }
    }

    /// The port takes at most this many bytes per `write` (0 makes it take nothing)
    pub fn limit_writes(&self, most: usize) {
        if let Some(recording) = self.recording() {
            recording.max_write.set(Some(most));
        }
    }

    /// Everything that was written, in order
    pub fn written(&self) -> Vec<u8> {
        self.recording()
            .map(|r| r.written.borrow().clone())
            .unwrap_or_default()
    }

    /// Every timeout that was set, in order
    pub fn timeouts(&self) -> Vec<Duration> {
        self.recording()
            .map(|r| r.timeouts.borrow().clone())
            .unwrap_or_default()
    }

    /// How many times the input was cleared
    pub fn clears(&self) -> u32 {
        self.recording().map(|r| r.clears.get()).unwrap_or_default()
    }

    /// Bytes that are readable and not read yet
    pub fn pending(&self) -> usize {
        self.recording()
            .map(|r| r.incoming.borrow().len())
            .unwrap_or_default()
    }
}

impl Transport for LocalTransport {
    fn read_exact(&self, buffer: &mut [u8]) -> Result<(), TransportError> {
        match self {
            LocalTransport::Broken(description) => {
                Err(TransportError::Peripheral(description.clone()))
            }
            LocalTransport::Silent(_) => Err(TransportError::Timeout),
            LocalTransport::Scripted(recording) => {
                let mut incoming = recording.incoming.borrow_mut();

                for slot in buffer.iter_mut() {
                    match incoming.pop_front() {
                        Some(byte) => *slot = byte,
                        None => return Err(TransportError::Timeout),
                    }
                }

                Ok(())
            }
        }
    }

    fn read(&self, buffer: &mut [u8]) -> Result<usize, TransportError> {
        match self {
            LocalTransport::Broken(description) => {
                Err(TransportError::Peripheral(description.clone()))
            }
            LocalTransport::Silent(_) => Err(TransportError::Timeout),
            LocalTransport::Scripted(recording) => {
                let mut incoming = recording.incoming.borrow_mut();
                let mut count = 0;

                while count < buffer.len() {
                    match incoming.pop_front() {
                        Some(byte) => {
                            buffer[count] = byte;
                            count += 1;
                        }
                        None => break,
                    }
                }

                if count == 0 {
                    Err(TransportError::Timeout)
                } else {
                    Ok(count)
                }
            }
        }
    }

    fn write(&self, buffer: &[u8]) -> Result<usize, TransportError> {
        match self.recording() {
            None => Err(self.broken_error()),
            Some(recording) => {
                let taken = buffer
                    .len()
                    .min(recording.max_write.get().unwrap_or(usize::MAX));
                recording
                    .written
                    .borrow_mut()
                    .extend_from_slice(&buffer[..taken]);

                Ok(taken)
            }
        }
    }

    fn flush(&self) -> Result<(), TransportError> {
        match self {
            LocalTransport::Broken(description) => {
                Err(TransportError::Peripheral(description.clone()))
            }
            LocalTransport::Silent(_) => Ok(()),
            LocalTransport::Scripted(recording) => {
                if let Some(reply) = recording.replies.borrow_mut().pop_front() {
                    recording.incoming.borrow_mut().extend(reply);
                }

                Ok(())
            }
        }
    }

    fn set_timeout(&self, timeout: Duration) -> Result<(), TransportError> {
        match self.recording() {
            None => Err(self.broken_error()),
            Some(recording) => {
                recording.timeouts.borrow_mut().push(timeout);

                Ok(())
            }
        }
    }

    fn clear_input(&self) -> Result<(), TransportError> {
        match self.recording() {
            None => Err(self.broken_error()),
            Some(recording) => {
                recording.clears.set(recording.clears.get() + 1);
                let mut incoming = recording.incoming.borrow_mut();
                incoming.clear();
                incoming.extend(recording.arriving.borrow_mut().drain(..));

                Ok(())
            }
        }
    }
}

impl LocalTransport {
    fn broken_error(&self) -> TransportError {
        match self {
            LocalTransport::Broken(description) => TransportError::Peripheral(description.clone()),
            _ => TransportError::Peripheral("not broken".to_string()),
        }
    }
}

mockall::mock! {
    pub Transport {}

    impl Transport for Transport {
        fn read_exact(&self, buffer: &mut [u8]) -> Result<(), TransportError>;
        fn read(&self, buffer: &mut [u8]) -> Result<usize, TransportError>;
        fn write(&self, buffer: &[u8]) -> Result<usize, TransportError>;
        fn flush(&self) -> Result<(), TransportError>;
        fn set_timeout(&self, timeout: Duration) -> Result<(), TransportError>;
        fn clear_input(&self) -> Result<(), TransportError>;
    }
}

#[cfg(test)]
mod tests {

    mod local_transport {
        mod read_exact {
            use crate::transport::mocks::LocalTransport;
            use contracts::error::TransportError;
            use contracts::transport::Transport;

            #[test]
            fn should_fill_the_buffer_when_scripted_bytes_are_waiting() {
                let transport = LocalTransport::scripted();
                transport.stale(&[1, 2, 3, 4]);
                let mut buffer = [0u8; 3];

                let result = transport.read_exact(&mut buffer);
                let left = transport.pending();

                assert!(result.is_ok());
                assert_eq!(buffer, [1, 2, 3]);
                assert_eq!(left, 1);
            }

            #[test]
            fn should_time_out_when_the_scripted_bytes_run_out() {
                let transport = LocalTransport::scripted();
                transport.stale(&[1, 2]);
                let mut buffer = [0u8; 3];

                let result = transport.read_exact(&mut buffer);

                assert!(matches!(result, Err(TransportError::Timeout)));
            }

            #[test]
            fn should_time_out_when_the_transport_is_silent() {
                let transport = LocalTransport::silent();
                let mut buffer = [0u8; 1];

                let result = transport.read_exact(&mut buffer);

                assert!(matches!(result, Err(TransportError::Timeout)));
            }

            #[test]
            fn should_fail_with_the_description_when_the_transport_is_broken() {
                let transport = LocalTransport::broken("cable pulled");
                let mut buffer = [0u8; 1];

                let result = transport.read_exact(&mut buffer);

                assert!(
                    matches!(result, Err(TransportError::Peripheral(ref d)) if d == "cable pulled")
                );
            }
        }

        mod read {
            use crate::transport::mocks::LocalTransport;
            use contracts::error::TransportError;
            use contracts::transport::Transport;

            #[test]
            fn should_return_what_is_there_when_less_than_the_buffer_is_waiting() {
                let transport = LocalTransport::scripted();
                transport.stale(&[9, 8]);
                let mut buffer = [0u8; 5];

                let count = transport.read(&mut buffer).unwrap();

                assert_eq!(count, 2);
                assert_eq!(&buffer[..2], [9, 8]);
            }

            #[test]
            fn should_time_out_when_nothing_is_waiting() {
                let transport = LocalTransport::scripted();
                let mut buffer = [0u8; 5];

                let result = transport.read(&mut buffer);

                assert!(matches!(result, Err(TransportError::Timeout)));
            }
        }

        mod write {
            use crate::transport::mocks::LocalTransport;
            use contracts::error::TransportError;
            use contracts::transport::Transport;

            #[test]
            fn should_record_what_was_written_when_the_transport_is_scripted() {
                let transport = LocalTransport::scripted();

                transport.write(&[1, 2]).unwrap();
                transport.write(&[3]).unwrap();
                let written = transport.written();

                assert_eq!(written, vec![1, 2, 3]);
            }

            #[test]
            fn should_record_what_was_written_when_the_transport_is_silent() {
                let transport = LocalTransport::silent();

                transport.write(&[7, 7]).unwrap();
                let written = transport.written();

                assert_eq!(written, vec![7, 7]);
            }

            #[test]
            fn should_take_only_the_limit_when_writes_are_limited() {
                let transport = LocalTransport::scripted();
                transport.limit_writes(3);

                let taken = transport.write(&[1, 2, 3, 4, 5]).unwrap();
                let written = transport.written();

                assert_eq!(taken, 3);
                assert_eq!(written, vec![1, 2, 3]);
            }

            #[test]
            fn should_fail_when_the_transport_is_broken() {
                let transport = LocalTransport::broken("gone");

                let result = transport.write(&[1]);

                assert!(matches!(result, Err(TransportError::Peripheral(_))));
            }
        }

        mod write_all {
            use crate::transport::mocks::LocalTransport;
            use contracts::error::TransportError;
            use contracts::transport::Transport;

            #[test]
            fn should_write_everything_when_the_port_takes_a_few_bytes_per_call() {
                let transport = LocalTransport::scripted();
                transport.limit_writes(3);

                let result = transport.write_all(&[1, 2, 3, 4, 5, 6, 7]);
                let written = transport.written();

                assert!(result.is_ok());
                assert_eq!(written, vec![1, 2, 3, 4, 5, 6, 7]);
            }

            #[test]
            fn should_fail_when_the_port_takes_nothing() {
                let transport = LocalTransport::scripted();
                transport.limit_writes(0);

                let result = transport.write_all(&[1]);

                assert!(matches!(result, Err(TransportError::Peripheral(_))));
            }
        }

        mod flush {
            use crate::transport::mocks::LocalTransport;
            use contracts::transport::Transport;

            #[test]
            fn should_release_one_scripted_reply_per_flush() {
                let transport = LocalTransport::scripted();
                transport.reply_with(&[1, 1]);
                transport.reply_with(&[2]);

                transport.flush().unwrap();
                let after_first = transport.pending();
                transport.flush().unwrap();
                let after_second = transport.pending();

                assert_eq!(after_first, 2);
                assert_eq!(after_second, 3);
            }

            #[test]
            fn should_release_nothing_before_the_flush() {
                let transport = LocalTransport::scripted();
                transport.reply_with(&[1, 1]);

                let pending = transport.pending();

                assert_eq!(pending, 0);
            }

            #[test]
            fn should_succeed_without_releasing_anything_when_the_transport_is_silent() {
                let transport = LocalTransport::silent();
                transport.reply_with(&[1, 1]);

                let result = transport.flush();
                let pending = transport.pending();

                assert!(result.is_ok());
                assert_eq!(pending, 0);
            }
        }

        mod set_timeout {
            use crate::transport::mocks::LocalTransport;
            use contracts::transport::Transport;
            use std::time::Duration;

            #[test]
            fn should_record_every_timeout_in_order() {
                let transport = LocalTransport::scripted();

                transport.set_timeout(Duration::from_secs(60)).unwrap();
                transport.set_timeout(Duration::from_millis(500)).unwrap();
                let timeouts = transport.timeouts();

                assert_eq!(
                    timeouts,
                    vec![Duration::from_secs(60), Duration::from_millis(500)]
                );
            }
        }

        mod clear_input {
            use crate::transport::mocks::LocalTransport;
            use contracts::transport::Transport;

            #[test]
            fn should_drop_the_waiting_bytes_and_count_the_call() {
                let transport = LocalTransport::scripted();
                transport.stale(&[1, 2, 3]);

                transport.clear_input().unwrap();
                let pending = transport.pending();
                let clears = transport.clears();

                assert_eq!(pending, 0);
                assert_eq!(clears, 1);
            }
        }
    }

    mod mock_transport {
        use crate::transport::mocks::MockTransport;
        use contracts::error::TransportError;
        use contracts::transport::Transport;

        #[test]
        fn should_answer_what_the_test_set_when_a_call_is_expected() {
            let mut transport = MockTransport::new();
            transport
                .expect_write()
                .times(1)
                .returning(|buffer| Ok(buffer.len()));

            let taken = transport.write(&[1, 2, 3]).unwrap();

            assert_eq!(taken, 3);
        }

        #[test]
        fn should_fill_the_buffer_the_test_gives_when_read_exact_is_expected() {
            let mut transport = MockTransport::new();
            transport.expect_read_exact().returning(|buffer| {
                buffer.fill(0xAB);
                Ok(())
            });
            let mut buffer = [0u8; 4];

            transport.read_exact(&mut buffer).unwrap();

            assert_eq!(buffer, [0xAB; 4]);
        }

        #[test]
        fn should_fail_the_way_the_test_set_when_the_port_is_to_time_out() {
            let mut transport = MockTransport::new();
            transport
                .expect_flush()
                .returning(|| Err(TransportError::Timeout));

            let result = transport.flush();

            assert!(matches!(result, Err(TransportError::Timeout)));
        }

        #[test]
        fn should_use_the_mocked_write_when_write_all_is_called() {
            let mut transport = MockTransport::new();
            // the port takes 2 of 5 bytes, then 2, then the last one
            let mut calls = 0;
            transport.expect_write().times(3).returning(move |buffer| {
                calls += 1;
                Ok(if calls < 3 { 2 } else { buffer.len() })
            });

            let result = transport.write_all(&[1, 2, 3, 4, 5]);

            assert!(result.is_ok());
        }

        #[test]
        #[should_panic(expected = "No matching expectation found")]
        fn should_panic_when_a_call_was_not_expected() {
            let transport = MockTransport::new();

            let _ = transport.clear_input();
        }
    }
}
