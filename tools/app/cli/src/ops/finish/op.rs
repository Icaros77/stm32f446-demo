use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper;
use crate::ops::parser::CommandArg;
use crate::peripherals::BaudRate;
use crate::protocol::{Protocol, WireCommand};

pub struct FinishOp;

impl FinishOp {
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Finish;

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;

        let mut proto = Protocol::with_uart(port, BaudRate::new(baud), timeout)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        proto
            .request(WireCommand::Finish, &[])
            .map_err(|error| OpError::Protocol { cmd, error })?;

        println!("image verified by the bootloader");

        Ok(())
    }
}
