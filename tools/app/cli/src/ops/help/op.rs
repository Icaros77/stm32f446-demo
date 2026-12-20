use crate::ops::execute::OpError;
use crate::ops::parser::CommandArg;

pub struct HelpOp;

const USAGE: &str = "\
usage: app <command> [port=PATH] [baud=N] [timeout=MS]

Talks to the STM32 bootloader. Enter it first: hold the blue USER button, press and
release the black RESET button, keep holding the blue one for about a second.

commands:
  help                         this text
  hello                        protocol version and largest payload of the bootloader
  selftest                     exercise the error paths (does not touch flash;
                               run it on a freshly reset bootloader)
  erase                        erase the app region
  upload file=PATH [boot]      erase, write the image, verify it; with `boot` start the app
  finish                       ask the bootloader to verify the image in flash
  boot                         start the app (only after a successful finish)
  record file=PATH seconds=N   record the microphone of the running app into a WAV file
                               (baud defaults to 921600; the app, not the bootloader, must be running)

options (default):
  port=PATH     serial port (/dev/ttyACM0)
  baud=N        baud rate (115200)
  timeout=MS    wait for each read, in milliseconds (500; erase always waits 60 s)

exit code: 0 ok, 1 the command failed, 2 the port cannot be used";

impl HelpOp {
    pub fn run(_args: Vec<CommandArg>) -> Result<(), OpError> {
        println!("{USAGE}");

        Ok(())
    }
}
