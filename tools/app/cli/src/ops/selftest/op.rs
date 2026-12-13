use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper;
use crate::ops::parser::CommandArg;
use crate::peripherals::BaudRate;
use crate::protocol::contract::{COMMAND_BYTE_OFFSET, START_BYTE};
use crate::protocol::{Framer, Protocol, ReplyStatus, WireCommand};
use crate::transport::Transport;
use std::time::Duration;

pub struct SelftestOp;

/// The bootloader drops a half frame after 500 ms of silence, wait a bit longer than that
const HALF_FRAME_WAIT: Duration = Duration::from_millis(800);

impl SelftestOp {
    /// Exercise the error paths of the protocol. Does not touch flash.
    /// Run it on a freshly reset bootloader: the BOOT check relies on no FINISH having
    /// succeeded yet.
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Selftest;

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;

        let mut proto = Protocol::with_uart(port, BaudRate::new(baud), timeout)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        let results = run_checks(&mut proto, cmd, HALF_FRAME_WAIT)?;

        let mut failures = 0;

        for (name, ok) in &results {
            println!("{}  {name}", if *ok { "pass" } else { "FAIL" });
            if !ok {
                failures += 1;
            }
        }

        if failures > 0 {
            return Err(OpError::Failed {
                cmd,
                description: format!("{failures} self-test check(s) failed"),
            });
        }

        println!("all checks passed");

        Ok(())
    }
}

/// Every check as (name, passed). A port or protocol failure aborts the whole run.
fn run_checks<T: Transport, F: Framer>(
    proto: &mut Protocol<T, F>,
    cmd: CommandKind,
    half_frame_wait: Duration,
) -> Result<Vec<(&'static str, bool)>, OpError> {
    let mut results: Vec<(&'static str, bool)> = Vec::new();

    // version 1, then the max payload 512 as a little endian u16
    let data = proto
        .request(WireCommand::Hello, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "hello reports version 1 and max payload 512",
        data == [1, 0x00, 0x02],
    ));

    // a frame with one bad crc byte
    let mut frame = proto
        .encode_request(WireCommand::Hello as u8, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    let last = frame.len() - 1;
    frame[last] ^= 0xFF;
    proto
        .clear_input()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    proto
        .send_raw(&frame)
        .map_err(|error| OpError::Protocol { cmd, error })?;
    let reply = proto
        .read_reply()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "bad crc is refused with 'bad crc'",
        reply.status == ReplyStatus::BadCrc,
    ));

    let reply = proto
        .transact(WireCommand::Hello as u8, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "still answers after a bad crc",
        reply.status == ReplyStatus::OK,
    ));

    let reply = proto
        .transact(0x42, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "unknown command is refused with 'bad command'",
        reply.status == ReplyStatus::BadCommand,
    ));

    let reply = proto
        .transact(WireCommand::Hello as u8, &[0x00])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "hello with a payload is refused with 'bad length'",
        reply.status == ReplyStatus::BadLength,
    ));

    let reply = proto
        .transact(WireCommand::Write as u8, &[0, 0, 0, 0])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "write without data is refused with 'bad length'",
        reply.status == ReplyStatus::BadLength,
    ));

    // oversized length: refused as soon as the 4-byte header arrived
    proto
        .clear_input()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    proto
        .send_raw(&[START_BYTE, WireCommand::Write as u8, 0xFF, 0xFF])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    let reply = proto
        .read_reply()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "oversized length is refused with 'bad length'",
        reply.status == ReplyStatus::BadLength,
    ));

    let reply = proto
        .transact(WireCommand::Hello as u8, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "still answers after an oversized length",
        reply.status == ReplyStatus::OK,
    ));

    // half a frame, then silence: dropped after 500 ms
    proto
        .send_raw(&[START_BYTE, WireCommand::Write as u8, 0x10])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    std::thread::sleep(half_frame_wait);
    let reply = proto
        .transact(WireCommand::Hello as u8, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "answers after a half frame timed out",
        reply.status == ReplyStatus::OK,
    ));

    // garbage before a frame is skipped
    let mut noisy = vec![0x00, 0x13, 0x37];
    noisy.extend(
        proto
            .encode_request(WireCommand::Hello as u8, &[])
            .map_err(|error| OpError::Protocol { cmd, error })?,
    );
    proto
        .clear_input()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    proto
        .send_raw(&noisy)
        .map_err(|error| OpError::Protocol { cmd, error })?;
    let reply = proto
        .read_reply()
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "noise before the start byte is skipped",
        reply.status == ReplyStatus::OK,
    ));

    let reply = proto
        .transact(WireCommand::Boot as u8, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    results.push((
        "boot before finish is refused with 'not ready'",
        reply.status == ReplyStatus::NotReady,
    ));

    // the frame the bad-crc check damaged must really have been a hello
    debug_assert_eq!(frame[COMMAND_BYTE_OFFSET], WireCommand::Hello as u8);

    Ok(results)
}

#[cfg(test)]
mod tests {

    mod helper {
        use crate::protocol::Protocol;
        use test_utils::framer::mocks::LocalFramer;
        use test_utils::transport::helper::queue_silence;
        use test_utils::transport::mocks::LocalTransport;

        /// The bootloader answers the next request with this reply
        pub use test_utils::transport::helper::queue_reply as queue;

        pub fn protocol() -> Protocol<LocalTransport, LocalFramer> {
            let transport = LocalTransport::scripted();

            Protocol::new(transport, LocalFramer::Lenient)
        }

        /// What a bootloader answers to the checks, in order. `damaged_frame_status` is what it
        /// says to the hello with the wrong crc: 1 (bad crc) when healthy.
        pub fn bootloader(t: &LocalTransport, damaged_frame_status: u8) {
            queue(t, 1, 0, &[1, 0x00, 0x02]); // hello
            queue(t, 1, damaged_frame_status, &[]); // the damaged frame
            queue(t, 1, 0, &[1, 0x00, 0x02]); // hello again
            queue(t, 0x42, 3, &[]); // unknown command
            queue(t, 1, 2, &[]); // hello with payload
            queue(t, 3, 2, &[]); // write without data
            queue(t, 3, 2, &[]); // oversized length
            queue(t, 1, 0, &[1, 0x00, 0x02]); // hello again
            queue_silence(t); // the half frame gets no answer
            queue(t, 1, 0, &[1, 0x00, 0x02]); // after the half frame
            queue(t, 1, 0, &[1, 0x00, 0x02]); // after the noise
            queue(t, 5, 5, &[]); // boot before finish
        }
    }

    mod run_checks {
        use super::helper::*;
        use crate::ops::CommandKind;
        use crate::ops::selftest::op::run_checks;
        use std::time::Duration;

        #[test]
        fn should_pass_every_check_when_bootloader_is_healthy() {
            let mut p = protocol();
            bootloader(p.transport(), 1);

            let results = run_checks(&mut p, CommandKind::Selftest, Duration::ZERO).unwrap();

            assert_eq!(results.len(), 11);
            for (name, ok) in results {
                assert!(ok, "{name}");
            }
        }

        #[test]
        fn should_fail_only_the_bad_crc_check_when_bootloader_accepts_the_damaged_frame() {
            let mut p = protocol();
            bootloader(p.transport(), 0);

            let results = run_checks(&mut p, CommandKind::Selftest, Duration::ZERO).unwrap();
            let failed: Vec<&str> = results
                .iter()
                .filter(|(_, ok)| !ok)
                .map(|(name, _)| *name)
                .collect();

            assert_eq!(failed, vec!["bad crc is refused with 'bad crc'"]);
        }

        #[test]
        fn should_send_a_hello_with_only_the_last_byte_flipped_when_testing_bad_crc() {
            let mut p = protocol();
            bootloader(p.transport(), 1);

            run_checks(&mut p, CommandKind::Selftest, Duration::ZERO).unwrap();
            let written = p.transport().written();
            let good = p.encode_request(1, &[]).unwrap();

            // the second frame written is the damaged hello
            assert_eq!(&written[8..15], &good[..7]);
            assert_eq!(written[15], good[7] ^ 0xFF);
        }

        #[test]
        fn should_send_the_oversized_header_the_half_frame_and_the_noise_when_running() {
            let mut p = protocol();
            bootloader(p.transport(), 1);

            run_checks(&mut p, CommandKind::Selftest, Duration::ZERO).unwrap();
            let written = p.transport().written();

            // these are not whole frames, so look for their bytes
            assert!(written.windows(4).any(|w| w == [0xA5, 0x03, 0xFF, 0xFF]));
            assert!(written.windows(3).any(|w| w == [0xA5, 0x03, 0x10]));
            assert!(written.windows(3).any(|w| w == [0x00, 0x13, 0x37]));
        }

        #[test]
        fn should_abort_when_nobody_answers() {
            let mut p = protocol();

            let result = run_checks(&mut p, CommandKind::Selftest, Duration::ZERO);

            assert!(result.is_err());
        }
    }
}
