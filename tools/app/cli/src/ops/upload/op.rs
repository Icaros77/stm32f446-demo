use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper::{self, parse};
use crate::ops::parser::CommandArg;
use crate::peripherals::BaudRate;
use crate::protocol::contract::MAX_PAYLOAD_SIZE;
use crate::protocol::{Framer, Protocol, ProtocolError, Refusal, WireCommand};
use crate::transport::Transport;
use std::io::Write;
use std::time::Duration;

pub struct UploadOp;

// What an app image must look like (boot/include/image.h). The `image` module will own
// these once it knows about images; until then the upload keeps its own copy.
const APP_SIZE: usize = 448 * 1024; // sectors 4..7
const IMAGE_HEADER_OFFSET: usize = 0x200;
const IMAGE_HEADER_SIZE: usize = 32;
const IMAGE_MAGIC: u32 = 0xB007AB1E;

/// A WRITE payload starts with the u32 offset, the data follows
const WRITE_OFFSET_SIZE: usize = 4;

/// Only for "bad crc": the bootloader did nothing with that frame, so sending it again is safe.
/// A timeout is never retried: the write may have happened and only the reply got lost.
const WRITE_RETRIES: usize = 3;

/// Erasing sectors 4..7 stalls the chip for seconds and the reply comes only afterwards
const ERASE_TIMEOUT: Duration = Duration::from_secs(60);

impl UploadOp {
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Upload;

        let path = args
            .iter()
            .find(|arg| arg.is_name(parse::FILE))
            .ok_or(OpError::MissingArgument {
                cmd,
                arg: parse::FILE.to_string(),
                description: "Missing the image to upload".to_string(),
            })?
            .value();

        let image = std::fs::read(path).map_err(|e| OpError::File {
            cmd,
            path: path.to_string(),
            description: e.to_string(),
        })?;

        check_image(&image).map_err(|description| OpError::File {
            cmd,
            path: path.to_string(),
            description,
        })?;

        let image = pad_to_word(image);
        let boot = args.iter().any(|arg| arg.is_name(parse::BOOT));

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;

        let mut proto = Protocol::with_uart(port, BaudRate::new(baud), timeout)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        upload_image(&mut proto, &image, boot, timeout, &mut std::io::stdout())
    }
}

/// Refuse files that cannot be an app image before touching the chip
fn check_image(image: &[u8]) -> Result<(), String> {
    if image.len() > APP_SIZE {
        return Err(format!(
            "the image is {} bytes, the app region is {APP_SIZE}",
            image.len()
        ));
    }

    if image.len() < IMAGE_HEADER_OFFSET + IMAGE_HEADER_SIZE {
        return Err("the image is too small to contain the image header".to_string());
    }

    let magic = u32::from_le_bytes(
        image[IMAGE_HEADER_OFFSET..IMAGE_HEADER_OFFSET + 4]
            .try_into()
            .unwrap(),
    );

    if magic != IMAGE_MAGIC {
        return Err(format!(
            "no image header at 0x{IMAGE_HEADER_OFFSET:X} (magic 0x{magic:08X})"
        ));
    }

    Ok(())
}

/// The flash is programmed in 4-byte words, the last chunk is padded with erased bytes
fn pad_to_word(mut image: Vec<u8>) -> Vec<u8> {
    while !image.len().is_multiple_of(4) {
        image.push(0xFF);
    }

    image
}

/// One WRITE, sent again when the bootloader says the frame arrived damaged
fn write_chunk<T: Transport, F: Framer>(
    proto: &mut Protocol<T, F>,
    offset: u32,
    data: &[u8],
) -> Result<(), ProtocolError> {
    let mut payload = Vec::with_capacity(WRITE_OFFSET_SIZE + data.len());
    payload.extend_from_slice(&offset.to_le_bytes());
    payload.extend_from_slice(data);

    for _ in 0..WRITE_RETRIES {
        let reply = proto.transact(WireCommand::Write as u8, &payload)?;

        match Refusal::try_from(reply.status) {
            Err(_) => return Ok(()), // OK
            Ok(Refusal::BadCrc) => continue,
            Ok(refusal) => return Err(ProtocolError::Refused(refusal)),
        }
    }

    // every try was answered with "bad crc"
    Err(ProtocolError::Refused(Refusal::BadCrc))
}

/// erase, write everything, FINISH, and BOOT if asked for. `image` is already padded.
fn upload_image<T: Transport, F: Framer>(
    proto: &mut Protocol<T, F>,
    image: &[u8],
    boot: bool,
    normal_timeout: Duration,
    out: &mut impl Write,
) -> Result<(), OpError> {
    let cmd = CommandKind::Upload;

    let data = proto
        .request(WireCommand::Hello, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;

    // version (u8), then the largest payload the bootloader takes (u16, little endian)
    let [_, lo, hi] = data[..] else {
        return Err(OpError::Failed {
            cmd,
            description: format!("the hello reply has {} data bytes, expected 3", data.len()),
        });
    };

    let max_payload = u16::from_le_bytes([lo, hi]);

    // Whole words, and nothing the bootloader would refuse as too long
    let chunk_size = (usize::from(max_payload)
        .min(MAX_PAYLOAD_SIZE)
        .saturating_sub(WRITE_OFFSET_SIZE))
        / 4
        * 4;

    if chunk_size == 0 {
        return Err(OpError::Failed {
            cmd,
            description: format!("the bootloader's max payload {max_payload} is too small"),
        });
    }

    let _ = writeln!(
        out,
        "erasing app region ({} KiB), this takes a few seconds ...",
        APP_SIZE / 1024
    );

    proto
        .set_timeout(ERASE_TIMEOUT)
        .map_err(|error| OpError::Protocol { cmd, error })?;
    proto
        .request(WireCommand::Erase, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    proto
        .set_timeout(normal_timeout)
        .map_err(|error| OpError::Protocol { cmd, error })?;

    let mut sent = 0usize;

    for (index, chunk) in image.chunks(chunk_size).enumerate() {
        let offset = (index * chunk_size) as u32;

        write_chunk(proto, offset, chunk).map_err(|error| match error {
            ProtocolError::Timeout | ProtocolError::Transport(_) | ProtocolError::BadReply(_) => {
                OpError::Protocol { cmd, error }
            }
            error => OpError::Failed {
                cmd,
                description: format!("write at 0x{offset:X} failed: {error}"),
            },
        })?;

        sent += chunk.len();
        let _ = write!(out, "\rwriting {sent}/{} bytes", image.len());
        let _ = out.flush();
    }

    let _ = writeln!(out);

    proto
        .request(WireCommand::Finish, &[])
        .map_err(|error| OpError::Protocol { cmd, error })?;
    let _ = writeln!(out, "image verified by the bootloader");

    if boot {
        proto
            .request(WireCommand::Boot, &[])
            .map_err(|error| OpError::Protocol { cmd, error })?;
        let _ = writeln!(out, "booting the app");
    }

    Ok(())
}

#[cfg(test)]
mod tests {

    mod helper {
        use crate::ops::execute::OpError;
        use crate::ops::upload::op::{IMAGE_HEADER_OFFSET, IMAGE_MAGIC, upload_image};
        use crate::protocol::Protocol;
        use std::time::Duration;
        use test_utils::framer::mocks::LocalFramer;
        use test_utils::transport::helper::{commands_written, requests_written};
        use test_utils::transport::mocks::LocalTransport;
        use test_utils::wire;

        /// The bootloader answers the next request with this reply
        pub use test_utils::transport::helper::queue_reply as queue;

        pub const NORMAL: Duration = Duration::from_millis(500);

        pub fn protocol() -> Protocol<LocalTransport, LocalFramer> {
            let transport = LocalTransport::scripted();

            Protocol::new(transport, LocalFramer::Lenient)
        }

        /// An image of this size; it has the header magic when it is big enough to hold one
        pub fn image(len: usize) -> Vec<u8> {
            let mut image = wire::pattern(len);

            // upload_image does not check the header (run() does), small test images have none
            if len >= IMAGE_HEADER_OFFSET + 4 {
                image[IMAGE_HEADER_OFFSET..IMAGE_HEADER_OFFSET + 4]
                    .copy_from_slice(&IMAGE_MAGIC.to_le_bytes());
            }

            image
        }

        /// hello, erase, one ok per write, finish, and boot when asked for, all answered ok
        pub fn script(proto: &Protocol<LocalTransport, LocalFramer>, writes: usize, boot: bool) {
            let t = proto.transport();

            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
            for _ in 0..writes {
                queue(t, 3, 0, &[]);
            }
            queue(t, 4, 0, &[]);
            if boot {
                queue(t, 5, 0, &[]);
            }
        }

        /// hello and erase answered ok, nothing else
        pub fn script_until_erase(proto: &Protocol<LocalTransport, LocalFramer>) {
            let t = proto.transport();

            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
        }

        /// What upload_image printed
        pub fn upload(
            proto: &mut Protocol<LocalTransport, LocalFramer>,
            image: &[u8],
            boot: bool,
        ) -> Result<String, OpError> {
            let mut out = Vec::new();

            let result = upload_image(proto, image, boot, NORMAL, &mut out);

            result.map(|_| String::from_utf8(out).unwrap())
        }

        /// The (command, payload) of every request that was written
        pub fn requests_sent(p: &Protocol<LocalTransport, LocalFramer>) -> Vec<(u8, Vec<u8>)> {
            requests_written(p.transport()).unwrap()
        }

        pub fn cmds_sent(p: &Protocol<LocalTransport, LocalFramer>) -> Vec<u8> {
            commands_written(p.transport()).unwrap()
        }
    }

    mod check_image {
        use super::helper::*;
        use crate::ops::upload::op::{APP_SIZE, check_image};

        #[test]
        fn should_pass_when_image_is_valid() {
            let img = image(0x1000);

            let result = check_image(&img);

            assert!(result.is_ok());
        }

        #[test]
        fn should_fail_when_the_header_magic_is_missing() {
            let img = vec![0u8; 0x1000];

            let result = check_image(&img);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_image_is_too_small_for_the_header() {
            let img = image(0x200 + 31);

            let result = check_image(&img);

            assert!(result.is_err());
        }

        #[test]
        fn should_fail_when_image_is_empty() {
            let result = check_image(&[]);

            assert!(result.is_err());
        }

        #[test]
        fn should_pass_when_image_is_exactly_the_app_size() {
            let img = image(APP_SIZE);

            let result = check_image(&img);

            assert!(result.is_ok());
        }

        #[test]
        fn should_fail_when_image_is_bigger_than_the_app_region() {
            let img = image(APP_SIZE + 1);

            let result = check_image(&img);

            assert!(result.is_err());
        }
    }

    mod pad_to_word {
        use crate::ops::upload::op::pad_to_word;

        #[test]
        fn should_pad_with_erased_bytes_when_length_is_not_a_multiple_of_four() {
            let one = pad_to_word(vec![1]);
            let six = pad_to_word(vec![1, 2, 3, 4, 5, 6]);

            assert_eq!(one, vec![1, 0xFF, 0xFF, 0xFF]);
            assert_eq!(six, vec![1, 2, 3, 4, 5, 6, 0xFF, 0xFF]);
        }

        #[test]
        fn should_not_change_the_image_when_length_is_a_multiple_of_four() {
            let padded = pad_to_word(vec![1, 2, 3, 4]);

            assert_eq!(padded, vec![1, 2, 3, 4]);
        }

        #[test]
        fn should_stay_empty_when_image_is_empty() {
            let padded = pad_to_word(vec![]);

            assert!(padded.is_empty());
        }
    }

    mod upload_image {
        use super::helper::*;
        use crate::ops::execute::OpError;
        use crate::ops::upload::op::{ERASE_TIMEOUT, WRITE_RETRIES};
        use crate::protocol::contract::MAX_PAYLOAD_SIZE;
        use crate::protocol::{ProtocolError, ReplyStatus};

        #[test]
        fn should_send_hello_erase_writes_finish_in_that_order_when_upload_succeeds() {
            let img = image(1200); // 508 + 508 + 184 bytes: 3 writes
            let mut p = protocol();
            script(&p, 3, false);

            upload(&mut p, &img, false).unwrap();
            let cmds = cmds_sent(&p);

            assert_eq!(cmds, vec![1, 2, 3, 3, 3, 4]);
        }

        #[test]
        fn should_send_aligned_offsets_and_the_image_bytes_in_order_when_image_is_split() {
            let img = image(1200);
            let mut p = protocol();
            script(&p, 3, false);

            upload(&mut p, &img, false).unwrap();
            let requests = requests_sent(&p);

            let mut rebuilt = vec![0u8; img.len()];
            for (_, payload) in requests.iter().filter(|(cmd, _)| *cmd == 3) {
                let offset = u32::from_le_bytes(payload[..4].try_into().unwrap()) as usize;

                assert_eq!(offset % 4, 0);
                assert!(payload.len() - 4 <= 508);
                rebuilt[offset..offset + payload.len() - 4].copy_from_slice(&payload[4..]);
            }
            assert_eq!(rebuilt, img);
        }

        #[test]
        fn should_use_the_largest_chunks_when_the_bootloader_takes_508_bytes_of_data() {
            let img = image(1000);
            let mut p = protocol();
            script(&p, 2, false);

            upload(&mut p, &img, false).unwrap();
            let requests = requests_sent(&p);

            // requests: hello, erase, then the first write
            assert_eq!(requests[2].1.len(), 4 + 508);
        }

        #[test]
        fn should_wait_long_for_the_erase_and_restore_the_normal_timeout_when_uploading() {
            let img = image(300);
            let mut p = protocol();
            script(&p, 1, false);

            upload(&mut p, &img, false).unwrap();
            let timeouts = p.transport().timeouts();

            assert_eq!(timeouts, vec![ERASE_TIMEOUT, NORMAL]);
        }

        #[test]
        fn should_not_send_boot_when_boot_is_not_asked_for() {
            let img = image(300);
            let mut p = protocol();
            script(&p, 1, false);

            upload(&mut p, &img, false).unwrap();
            let cmds = cmds_sent(&p);

            assert!(!cmds.contains(&5));
        }

        #[test]
        fn should_send_boot_last_when_boot_is_asked_for() {
            let img = image(300);
            let mut p = protocol();
            script(&p, 1, true);

            let text = upload(&mut p, &img, true).unwrap();
            let cmds = cmds_sent(&p);

            assert_eq!(cmds.last(), Some(&5));
            assert!(text.contains("booting the app"));
        }

        #[test]
        fn should_end_the_progress_at_the_full_size_when_upload_succeeds() {
            let img = image(300);
            let mut p = protocol();
            script(&p, 1, false);

            let text = upload(&mut p, &img, false).unwrap();

            assert!(text.contains("writing 300/300 bytes"));
            assert!(text.contains("image verified by the bootloader"));
        }

        #[test]
        fn should_send_the_same_frame_again_when_write_reports_bad_crc() {
            let img = image(300);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
            queue(t, 3, 1, &[]); // bad crc
            queue(t, 3, 0, &[]); // the second try is fine
            queue(t, 4, 0, &[]);

            upload(&mut p, &img, false).unwrap();
            let requests = requests_sent(&p);

            let writes: Vec<_> = requests.iter().filter(|(cmd, _)| *cmd == 3).collect();
            assert_eq!(writes.len(), 2);
            assert_eq!(writes[0], writes[1]); // the very same frame
        }

        #[test]
        fn should_give_up_after_the_retries_when_write_keeps_reporting_bad_crc() {
            let img = image(300);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
            for _ in 0..5 {
                queue(t, 3, 1, &[]);
            }

            let result = upload(&mut p, &img, false);
            let cmds = cmds_sent(&p);

            assert!(result.is_err());
            let writes = cmds.iter().filter(|cmd| **cmd == 3).count();
            assert_eq!(writes, WRITE_RETRIES);
        }

        #[test]
        fn should_stop_without_retry_or_finish_when_write_fails() {
            let img = image(1200);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
            queue(t, 3, ReplyStatus::HandlerFailed as u8, &[]);

            let result = upload(&mut p, &img, true);
            let cmds = cmds_sent(&p);

            assert!(matches!(result, Err(OpError::Failed { .. })));
            assert_eq!(cmds, vec![1, 2, 3]);
        }

        #[test]
        fn should_not_retry_when_the_write_reply_is_lost() {
            // silence after the write: it may have happened, so do not write the same words again
            let img = image(300);
            let mut p = protocol();
            script_until_erase(&p);

            let result = upload(&mut p, &img, false);
            let cmds = cmds_sent(&p);

            assert!(matches!(
                result,
                Err(OpError::Protocol {
                    error: ProtocolError::Timeout,
                    ..
                })
            ));
            let writes = cmds.iter().filter(|cmd| **cmd == 3).count();
            assert_eq!(writes, 1);
        }

        #[test]
        fn should_not_boot_when_finish_fails() {
            let img = image(300);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, 0, &[]);
            queue(t, 3, 0, &[]);
            queue(t, 4, ReplyStatus::HandlerFailed as u8, &[]);

            let result = upload(&mut p, &img, true);
            let cmds = cmds_sent(&p);

            assert!(result.is_err());
            assert_eq!(cmds, vec![1, 2, 3, 4]);
        }

        #[test]
        fn should_write_nothing_when_erase_fails() {
            let img = image(300);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x00, 0x02]);
            queue(t, 2, ReplyStatus::HandlerFailed as u8, &[]);

            let result = upload(&mut p, &img, false);
            let cmds = cmds_sent(&p);

            assert!(result.is_err());
            assert_eq!(cmds, vec![1, 2]);
        }

        #[test]
        fn should_use_smaller_aligned_chunks_when_max_payload_is_small() {
            let img = image(80);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0x23, 0x00]); // max payload 35: 4 + 28 data
            queue(t, 2, 0, &[]);
            for _ in 0..3 {
                queue(t, 3, 0, &[]);
            }
            queue(t, 4, 0, &[]);

            upload(&mut p, &img, false).unwrap();
            let requests = requests_sent(&p);

            let sizes: Vec<usize> = requests
                .iter()
                .filter(|(cmd, _)| *cmd == 3)
                .map(|(_, payload)| payload.len() - 4)
                .collect();
            assert_eq!(sizes, vec![28, 28, 24]);
        }

        #[test]
        fn should_fail_when_max_payload_is_too_small_for_one_word() {
            let img = image(300);
            let mut p = protocol();
            queue(p.transport(), 1, 0, &[1, 0x07, 0x00]); // max payload 7

            let result = upload(&mut p, &img, false);

            assert!(matches!(result, Err(OpError::Failed { .. })));
        }

        #[test]
        fn should_cap_the_chunks_when_max_payload_is_beyond_the_protocol_limit() {
            let img = image(1000);
            let mut p = protocol();
            let t = p.transport();
            queue(t, 1, 0, &[1, 0xFF, 0xFF]); // claims 65535
            queue(t, 2, 0, &[]);
            queue(t, 3, 0, &[]);
            queue(t, 3, 0, &[]);
            queue(t, 4, 0, &[]);

            upload(&mut p, &img, false).unwrap();
            let requests = requests_sent(&p);

            assert!(
                requests
                    .iter()
                    .all(|(_, payload)| payload.len() <= MAX_PAYLOAD_SIZE)
            );
        }
    }
}
