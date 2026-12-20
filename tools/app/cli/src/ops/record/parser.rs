use crate::args::Arg;
use crate::ops::execute::{Command, CommandKind};
use crate::ops::helper::parse::{default_baud_rate, default_port, default_timeout_ms};
use crate::ops::helper::{FnMatches, Matcher};
use crate::ops::parser::OpParserContract;

pub struct RecordOpParser;

impl OpParserContract for RecordOpParser {
    type Output = Command;

    fn command(&self) -> &str {
        AsRef::<str>::as_ref(&CommandKind::Record)
    }

    fn parse(&self, args: &[Arg]) -> Option<Self::Output> {
        let bindings: FnMatches<5> = [
            crate::ops::helper::parse::port,
            crate::ops::helper::parse::baud_rate,
            crate::ops::helper::parse::timeout,
            crate::ops::helper::parse::file,
            crate::ops::helper::parse::seconds,
        ];

        let matcher = Matcher::new(&bindings);

        let [port, baud, timeout, file, seconds] = Matcher::try_match(&matcher, args);

        // There is nowhere to write without the file, and nothing to stop the recording without
        // the seconds
        let file = file?;
        let seconds = seconds?;

        let resolved_args = vec![
            port.unwrap_or_else(|| default_port("/dev/ttyACM0")),
            // the firmware streams audio faster than it talks to the bootloader
            baud.unwrap_or_else(|| default_baud_rate("921600")),
            timeout.unwrap_or_else(|| default_timeout_ms("500")),
            file,
            seconds,
        ];

        Some(Command::new(CommandKind::Record, resolved_args))
    }
}

#[cfg(test)]
mod tests {

    mod parse {
        use crate::args::{Arg, RawArg};
        use crate::ops::parser::{CommandArg, OpParserContract};
        use crate::ops::record::RecordOpParser;

        fn plain(text: &str) -> Arg {
            Arg::new(RawArg::new(text).unwrap())
        }

        fn value<'a>(args: &'a [CommandArg], name: &str) -> Option<&'a str> {
            args.iter()
                .find(|arg| arg.is_name(name))
                .map(CommandArg::value)
        }

        #[test]
        fn should_fill_the_defaults_when_only_file_and_seconds_are_given() {
            let given = [plain("file=out.wav"), plain("seconds=10")];

            let command = RecordOpParser.parse(&given).unwrap();

            let resolved = command.args();
            assert_eq!(value(resolved, "port"), Some("/dev/ttyACM0"));
            assert_eq!(value(resolved, "baud"), Some("921600"));
            assert_eq!(value(resolved, "timeout"), Some("500"));
            assert_eq!(value(resolved, "file"), Some("out.wav"));
            assert_eq!(value(resolved, "seconds"), Some("10"));
        }

        #[test]
        fn should_keep_what_is_given_when_the_options_are_given() {
            let given = [
                plain("seconds=3"),
                plain("baud=460800"),
                plain("file=a.wav"),
                plain("port=/dev/ttyUSB0"),
                plain("timeout=1000"),
            ];

            let command = RecordOpParser.parse(&given).unwrap();

            let resolved = command.args();
            assert_eq!(value(resolved, "port"), Some("/dev/ttyUSB0"));
            assert_eq!(value(resolved, "baud"), Some("460800"));
            assert_eq!(value(resolved, "timeout"), Some("1000"));
        }

        #[test]
        fn should_refuse_when_the_file_is_missing() {
            let given = [plain("seconds=10")];

            let command = RecordOpParser.parse(&given);

            assert!(command.is_none());
        }

        #[test]
        fn should_refuse_when_the_seconds_are_missing() {
            let given = [plain("file=out.wav")];

            let command = RecordOpParser.parse(&given);

            assert!(command.is_none());
        }
    }
}
