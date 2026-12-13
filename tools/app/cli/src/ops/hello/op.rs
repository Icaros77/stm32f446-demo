use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper;
use crate::ops::parser::CommandArg;
use crate::peripherals::BaudRate;
use crate::protocol::{Protocol, WireCommand};

pub struct HelloOp;

impl HelloOp {
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Hello;

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;

        let mut proto = Protocol::with_uart(port, BaudRate::new(baud), timeout)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        let data = proto
            .request(WireCommand::Hello, &[])
            .map_err(|error| OpError::Protocol { cmd, error })?;

        // version (u8), then the largest payload the bootloader takes (u16, little endian)
        let [version, lo, hi] = data[..] else {
            return Err(OpError::Failed {
                cmd,
                description: format!("the hello reply has {} data bytes, expected 3", data.len()),
            });
        };

        println!(
            "bootloader protocol version {version}, max payload {} bytes",
            u16::from_le_bytes([lo, hi])
        );

        Ok(())
    }
}
