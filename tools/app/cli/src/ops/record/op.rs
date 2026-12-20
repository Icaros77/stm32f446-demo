use crate::audio::{self, CaptureError};
use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper;
use crate::ops::parser::CommandArg;
use crate::peripherals::{BaudRate, Uart};
use crate::protocol::ProtocolError;
use crate::transport::TransportUart;

pub struct RecordOp;

impl RecordOp {
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Record;

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;
        let file = helper::file(cmd, &args)?;
        let seconds = helper::seconds(cmd, &args)?;

        let uart =
            Uart::from_path(port, BaudRate::new(baud), timeout).map_err(|e| OpError::Protocol {
                cmd,
                error: ProtocolError::Transport(format!("cannot open {port}: {e}")),
            })?;
        let transport = TransportUart::new(uart);

        println!("recording {seconds} s from {port} into {file}");

        let capture = audio::capture(&transport, seconds).map_err(|error| match error {
            CaptureError::Port(description) => OpError::Protocol {
                cmd,
                error: ProtocolError::Transport(description),
            },
            other => OpError::Failed {
                cmd,
                description: other.to_string(),
            },
        })?;

        let bytes =
            audio::wav::file_bytes(capture.rate_hz, &capture.samples).ok_or(OpError::Failed {
                cmd,
                description: "the recording is too long for a WAV file".to_string(),
            })?;

        std::fs::write(file, &bytes).map_err(|e| OpError::File {
            cmd,
            path: file.to_string(),
            description: e.to_string(),
        })?;

        println!(
            "{} samples at {} Hz in {} packets: {} lost (silence), {} damaged, {} stray bytes skipped",
            capture.samples.len(),
            capture.rate_hz,
            capture.packets,
            capture.lost_packets,
            capture.corrupt_packets,
            capture.discarded_bytes,
        );

        Ok(())
    }
}
