use crate::args::Arg;
use crate::ops::execute::{Command, CommandKind};
use crate::ops::helper::parse::{default_baud_rate, default_port, default_timeout_ms};
use crate::ops::helper::{FnMatches, Matcher};
use crate::ops::parser::OpParserContract;

pub struct UploadOpParser;

impl OpParserContract for UploadOpParser {

    type Output = Command;

    fn command(&self) -> &str {
        AsRef::<str>::as_ref(&CommandKind::Upload)
    }

    fn parse(&self, args: &[Arg]) -> Option<Self::Output> {

        let bindings: FnMatches<5> = [
            crate::ops::helper::parse::port,
            crate::ops::helper::parse::baud_rate,
            crate::ops::helper::parse::timeout,
            crate::ops::helper::parse::file,
            crate::ops::helper::parse::boot_flag,
        ];

        let matcher = Matcher::new(&bindings);

        let [port, baud, timeout, file, boot] = Matcher::try_match(&matcher, args);

        // There is nothing to upload without the file
        let file = file?;

        let mut resolved_args = vec![
            port.unwrap_or_else(|| default_port("/dev/ttyACM0")),
            baud.unwrap_or_else(|| default_baud_rate("115200")),
            timeout.unwrap_or_else(|| default_timeout_ms("500")),
            file,
        ];

        // `boot` is only there when it was asked for
        if let Some(boot) = boot {
            resolved_args.push(boot);
        }

        Some(Command::new(CommandKind::Upload, resolved_args))
    }
}
