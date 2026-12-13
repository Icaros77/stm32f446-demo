use crate::ops::CommandKind;
use crate::ops::execute::OpError;
use crate::ops::helper;
use crate::ops::parser::CommandArg;
use crate::peripherals::BaudRate;
use crate::protocol::{Protocol, WireCommand};
use std::time::Duration;

pub struct EraseOp;

/// Erasing sectors 4..7 stalls the chip for seconds and the reply comes only afterwards
const ERASE_TIMEOUT: Duration = Duration::from_secs(60);

impl EraseOp {
    pub fn run(args: Vec<CommandArg>) -> Result<(), OpError> {
        let cmd = CommandKind::Erase;

        let port = helper::port(cmd, &args)?;
        let baud = helper::baud(cmd, &args)?;
        let timeout = helper::timeout(cmd, &args)?;

        let mut proto = Protocol::with_uart(port, BaudRate::new(baud), timeout)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        proto
            .set_timeout(ERASE_TIMEOUT)
            .map_err(|error| OpError::Protocol { cmd, error })?;

        println!("erasing the app region, this takes a few seconds ...");

        proto
            .request(WireCommand::Erase, &[])
            .map_err(|error| OpError::Protocol { cmd, error })?;

        println!("app region erased");

        Ok(())
    }
}
