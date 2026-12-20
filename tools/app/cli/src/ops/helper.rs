use crate::args::Arg;
use crate::ops::execute::{CommandKind, OpError};
use crate::ops::parser::CommandArg;
use std::time::Duration;

pub type FnMatch = fn(&Arg) -> Option<CommandArg>;
pub type FnMatches<const N: usize> = [FnMatch; N];

pub struct Matcher<'a, const N: usize> {
    f: &'a FnMatches<N>,
}

impl<'a, const N: usize> Matcher<'a, N> {
    pub fn new(matches: &'a FnMatches<N>) -> Matcher<'a, N> {
        Self { f: matches }
    }

    pub fn try_match(&self, args: &[Arg]) -> [Option<CommandArg>; N] {
        std::array::from_fn(|i| {
            let func = self.f[i];
            args.iter().find_map(func)
        })
    }

    #[allow(unused)]
    pub fn must_match(&self, args: &[Arg]) -> Option<[CommandArg; N]> {
        let mut results: [Option<CommandArg>; N] = [const { None }; N];

        for (slot, func) in results.iter_mut().zip(self.f.iter()) {
            *slot = Some(args.iter().find_map(func)?);
        }

        // It is safe to unwrap them since they were already unwrapped from the ? operator
        // we need to do this because of the additional Some() in the for in block
        Some(results.map(Option::unwrap))
    }
}

pub mod parse {
    use crate::args::Arg;
    use crate::ops::parser::CommandArg;

    pub const PORT: &str = "port";
    pub const BAUD_RATE: &str = "baud";
    pub const TIMEOUT: &str = "timeout";
    pub const FILE: &str = "file";
    pub const BOOT: &str = "boot";
    pub const SECONDS: &str = "seconds";

    pub fn default_port(value: &str) -> CommandArg {
        CommandArg::new(PORT, value)
    }

    pub fn default_baud_rate(value: &str) -> CommandArg {
        CommandArg::new(BAUD_RATE, value)
    }

    pub fn default_timeout_ms(value: &str) -> CommandArg {
        CommandArg::new(TIMEOUT, value)
    }

    pub fn baud_rate(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if borrowed.is_empty() {
            return None;
        }

        if !borrowed.is_ascii() {
            return None;
        }

        if !borrowed.starts_with(BAUD_RATE) {
            return None;
        }

        // we get the position of the first blank or '=' char
        // the rest is supposed to be an unsigned integer. if not then we return None
        let n = borrowed.find(|c: char| c.eq(&' ') || c.eq(&'='))?;

        // baudrate starting with 0 makes no sense
        let slice = borrowed.get(n + 1..)?;

        if slice.is_empty() {
            return None;
        }

        if slice.starts_with('0') {
            return None;
        }

        if !slice.chars().all(|c: char| c.is_ascii_digit()) {
            return None;
        }

        Some(CommandArg::new(BAUD_RATE, slice))
    }

    pub fn port(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if borrowed.is_empty() {
            return None;
        }

        if !borrowed.is_ascii() {
            return None;
        }

        if !borrowed.starts_with(PORT) {
            return None;
        }

        if borrowed.ends_with('/') {
            return None;
        }

        let n = borrowed.find(|c: char| c.eq(&' ') || c.eq(&'='))?;

        let slice = borrowed.get(n + 1..)?;

        if !slice.starts_with('/') {
            return None;
        }

        // we only check that it vaguely resembles a path to a file descriptor
        // the executable will fail if the port does not exist
        if !slice
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, '/' | '.' | '-' | '_' | ':'))
        {
            return None;
        }
        Some(CommandArg::new(PORT, slice))
    }

    pub fn timeout(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if borrowed.is_empty() {
            return None;
        }

        if !borrowed.is_ascii() {
            return None;
        }

        if !borrowed.starts_with(TIMEOUT) {
            return None;
        }

        // we get the position of the first blank or '=' char
        // the rest is supposed to be an unsigned integer. if not then we return None
        let n = borrowed.find(|c: char| c.eq(&' ') || c.eq(&'='))?;

        // timeout starting with 0 makes no sense
        let slice = borrowed.get(n + 1..)?;

        if slice.is_empty() {
            return None;
        }

        if slice.starts_with('0') {
            return None;
        }

        if !slice.chars().all(|c: char| c.is_ascii_digit()) {
            return None;
        }

        Some(CommandArg::new(TIMEOUT, slice))
    }

    /// `file=PATH`, the image to upload
    pub fn file(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if !borrowed.starts_with(FILE) {
            return None;
        }

        let n = borrowed.find(|c: char| c.eq(&' ') || c.eq(&'='))?;
        let slice = borrowed.get(n + 1..)?;

        if slice.is_empty() {
            return None;
        }

        Some(CommandArg::new(FILE, slice))
    }

    /// `seconds=N`, how long a recording lasts
    pub fn seconds(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if !borrowed.starts_with(SECONDS) {
            return None;
        }

        let n = borrowed.find(|c: char| c.eq(&' ') || c.eq(&'='))?;
        let slice = borrowed.get(n + 1..)?;

        // a recording of 0 seconds makes no sense, and a number has no leading zero
        if slice.is_empty() || slice.starts_with('0') {
            return None;
        }

        if !slice.chars().all(|c: char| c.is_ascii_digit()) {
            return None;
        }

        Some(CommandArg::new(SECONDS, slice))
    }

    /// The bare word `boot`: start the app after a good upload
    pub fn boot_flag(arg: &Arg) -> Option<CommandArg> {
        use std::borrow::Borrow;

        let borrowed: &str = arg.borrow();

        if borrowed != BOOT {
            return None;
        }

        Some(CommandArg::new(BOOT, "true"))
    }
}

/// The serial port, `port=` of the command line
pub(super) fn port(cmd: CommandKind, args: &[CommandArg]) -> Result<&str, OpError> {
    let port =
        args.iter()
            .find(|arg| arg.is_name(parse::PORT))
            .ok_or(OpError::MissingArgument {
                cmd,
                arg: parse::PORT.to_string(),
                description: "Missing port for UART".to_string(),
            })?;

    Ok(port.value())
}

/// The file to read or write, `file=` of the command line
pub(super) fn file(cmd: CommandKind, args: &[CommandArg]) -> Result<&str, OpError> {
    let file =
        args.iter()
            .find(|arg| arg.is_name(parse::FILE))
            .ok_or(OpError::MissingArgument {
                cmd,
                arg: parse::FILE.to_string(),
                description: "Missing file".to_string(),
            })?;

    Ok(file.value())
}

/// The longest recording: 10 minutes is 19 MB of samples, kept in memory until the file is written
const MAX_SECONDS: u32 = 600;

/// How long a recording lasts, `seconds=` of the command line
pub(super) fn seconds(cmd: CommandKind, args: &[CommandArg]) -> Result<u32, OpError> {
    let seconds = args
        .iter()
        .find(|arg| arg.is_name(parse::SECONDS))
        .ok_or(OpError::MissingArgument {
            cmd,
            arg: parse::SECONDS.to_string(),
            description: "Missing duration of the recording".to_string(),
        })?
        .value()
        .parse::<u32>()
        .map_err(|e| OpError::InvalidArgument {
            cmd,
            arg: parse::SECONDS.to_string(),
            description: format!("Invalid duration parsing. Error: {e}"),
        })?;

    if seconds > MAX_SECONDS {
        return Err(OpError::InvalidArgument {
            cmd,
            arg: parse::SECONDS.to_string(),
            description: format!("a recording is at most {MAX_SECONDS} seconds"),
        });
    }

    Ok(seconds)
}

/// The baud rate, `baud=` of the command line
pub(super) fn baud(cmd: CommandKind, args: &[CommandArg]) -> Result<usize, OpError> {
    args.iter()
        .find(|arg| arg.is_name(parse::BAUD_RATE))
        .ok_or(OpError::MissingArgument {
            cmd,
            arg: parse::BAUD_RATE.to_string(),
            description: "Missing baud rate for UART".to_string(),
        })?
        .value()
        .parse::<usize>()
        .map_err(|e| OpError::InvalidArgument {
            cmd,
            arg: parse::BAUD_RATE.to_string(),
            description: format!("Invalid baud rate parsing. Error: {e}"),
        })
}

/// The timeout of every read, `timeout=` of the command line in milliseconds
pub(super) fn timeout(cmd: CommandKind, args: &[CommandArg]) -> Result<Duration, OpError> {
    let ms = args
        .iter()
        .find(|arg| arg.is_name(parse::TIMEOUT))
        .ok_or(OpError::MissingArgument {
            cmd,
            arg: parse::TIMEOUT.to_string(),
            description: "Missing timeout for UART".to_string(),
        })?
        .value()
        .parse::<u64>()
        .map_err(|e| OpError::InvalidArgument {
            cmd,
            arg: parse::TIMEOUT.to_string(),
            description: format!("Invalid timeout parsing. Error: {e}"),
        })?;

    Ok(Duration::from_millis(ms))
}

#[cfg(test)]
mod tests {

    mod helper {
        use crate::args::{Arg, RawArg};
        use crate::ops::parser::CommandArg;

        /// An argument the way the command line parser sees it
        pub fn plain(text: &str) -> Arg {
            let raw = RawArg::new(text).unwrap();

            Arg::new(raw)
        }

        /// The resolved arguments of a command
        pub fn args(pairs: &[(&str, &str)]) -> Vec<CommandArg> {
            pairs
                .iter()
                .map(|(name, value)| CommandArg::new(*name, *value))
                .collect()
        }
    }

    // ---- matching `name=value` on the command line ----

    mod parse_port {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_accept_when_path_is_a_by_id_path_with_dashes_underscores_dots_and_colons() {
            let arg =
                plain("port=/dev/serial/by-id/usb-STMicroelectronics_STLink_VCP_0670-if02.0:1");

            let matched = parse::port(&arg).unwrap();
            let value = matched.value();

            assert_eq!(
                value,
                "/dev/serial/by-id/usb-STMicroelectronics_STLink_VCP_0670-if02.0:1"
            );
        }

        #[test]
        fn should_refuse_when_path_is_not_absolute() {
            let arg = plain("port=ttyACM0");

            let matched = parse::port(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_path_contains_a_space() {
            let arg = plain("port=/dev/tty ACM0");

            let matched = parse::port(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_path_contains_a_semicolon() {
            let arg = plain("port=/dev/ttyACM0;rm");

            let matched = parse::port(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_value_is_empty() {
            let arg = plain("port=");

            let matched = parse::port(&arg);

            assert!(matched.is_none());
        }
    }

    mod parse_baud_rate {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_accept_when_value_is_digits() {
            let arg = plain("baud=115200");

            let matched = parse::baud_rate(&arg).unwrap();
            let value = matched.value();

            assert_eq!(value, "115200");
        }

        #[test]
        fn should_refuse_when_value_is_empty() {
            let arg = plain("baud=");

            let matched = parse::baud_rate(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_value_is_zero() {
            let arg = plain("baud=0");

            let matched = parse::baud_rate(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_value_is_not_a_number() {
            let arg = plain("baud=12a");

            let matched = parse::baud_rate(&arg);

            assert!(matched.is_none());
        }
    }

    mod parse_timeout {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_accept_when_value_is_digits() {
            let arg = plain("timeout=500");

            let matched = parse::timeout(&arg).unwrap();
            let value = matched.value();

            assert_eq!(value, "500");
        }

        #[test]
        fn should_refuse_when_value_is_empty() {
            let arg = plain("timeout=");

            let matched = parse::timeout(&arg);

            assert!(matched.is_none());
        }
    }

    mod parse_file {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_return_everything_after_the_equal_sign() {
            let arg = plain("file=build/firmware.bin");

            let matched = parse::file(&arg).unwrap();
            let value = matched.value();

            assert_eq!(value, "build/firmware.bin");
        }

        #[test]
        fn should_refuse_when_value_is_empty() {
            let arg = plain("file=");

            let matched = parse::file(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_there_is_no_equal_sign() {
            let arg = plain("firmware.bin");

            let matched = parse::file(&arg);

            assert!(matched.is_none());
        }
    }

    mod parse_boot_flag {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_accept_when_arg_is_the_bare_word() {
            let arg = plain("boot");

            let matched = parse::boot_flag(&arg);

            assert!(matched.is_some());
        }

        #[test]
        fn should_refuse_when_arg_has_a_value() {
            let arg = plain("boot=1");

            let matched = parse::boot_flag(&arg);

            assert!(matched.is_none());
        }

        #[test]
        fn should_refuse_when_arg_is_a_longer_word() {
            let arg = plain("reboot");

            let matched = parse::boot_flag(&arg);

            assert!(matched.is_none());
        }
    }

    // ---- reading the resolved arguments of a command ----

    mod port {
        use super::helper::*;
        use crate::ops::execute::{CommandKind, OpError};
        use crate::ops::helper::port;

        #[test]
        fn should_return_the_value_when_port_argument_is_given() {
            let given = args(&[("baud", "115200"), ("port", "/dev/ttyACM0")]);

            let result = port(CommandKind::Hello, &given);

            assert_eq!(result.unwrap(), "/dev/ttyACM0");
        }

        #[test]
        fn should_fail_naming_the_argument_and_the_command_when_port_is_missing() {
            let given = args(&[("baud", "115200")]);

            let result = port(CommandKind::Erase, &given);

            assert!(matches!(
                result,
                Err(OpError::MissingArgument { cmd: CommandKind::Erase, ref arg, .. }) if arg == "port"
            ));
        }
    }

    mod baud {
        use super::helper::*;
        use crate::ops::execute::{CommandKind, OpError};
        use crate::ops::helper::baud;

        #[test]
        fn should_parse_the_number_when_baud_is_given() {
            let given = args(&[("baud", "115200")]);

            let result = baud(CommandKind::Hello, &given);

            assert_eq!(result.unwrap(), 115200);
        }

        #[test]
        fn should_fail_when_baud_is_missing() {
            let given = args(&[]);

            let result = baud(CommandKind::Hello, &given);

            assert!(matches!(result, Err(OpError::MissingArgument { .. })));
        }

        #[test]
        fn should_fail_when_baud_is_not_a_number() {
            for bad in ["fast", "-1", "1.5", "99999999999999999999999999"] {
                let given = args(&[("baud", bad)]);

                let result = baud(CommandKind::Hello, &given);

                assert!(
                    matches!(result, Err(OpError::InvalidArgument { .. })),
                    "{bad}"
                );
            }
        }
    }

    mod parse_seconds {
        use super::helper::*;
        use crate::ops::helper::parse;

        #[test]
        fn should_accept_when_value_is_digits() {
            let arg = plain("seconds=10");

            let matched = parse::seconds(&arg).unwrap();
            let value = matched.value();

            assert_eq!(value, "10");
        }

        #[test]
        fn should_refuse_when_value_is_empty_zero_or_not_a_number() {
            for bad in [
                "seconds=",
                "seconds=0",
                "seconds=05",
                "seconds=ten",
                "seconds=-3",
                "seconds=2.5",
            ] {
                let arg = plain(bad);

                let matched = parse::seconds(&arg);

                assert!(matched.is_none(), "{bad}");
            }
        }

        #[test]
        fn should_refuse_when_the_argument_is_another_one() {
            let arg = plain("timeout=500");

            let matched = parse::seconds(&arg);

            assert!(matched.is_none());
        }
    }

    mod timeout {
        use super::helper::*;
        use crate::ops::execute::{CommandKind, OpError};
        use crate::ops::helper::timeout;
        use std::time::Duration;

        #[test]
        fn should_return_milliseconds_when_timeout_is_given() {
            let given = args(&[("timeout", "500")]);

            let result = timeout(CommandKind::Hello, &given);

            assert_eq!(result.unwrap(), Duration::from_millis(500));
        }

        #[test]
        fn should_fail_when_timeout_is_missing() {
            let given = args(&[]);

            let result = timeout(CommandKind::Hello, &given);

            assert!(matches!(result, Err(OpError::MissingArgument { .. })));
        }

        #[test]
        fn should_fail_when_timeout_is_not_a_number() {
            for bad in ["soon", "-5", "2.5"] {
                let given = args(&[("timeout", bad)]);

                let result = timeout(CommandKind::Hello, &given);

                assert!(
                    matches!(result, Err(OpError::InvalidArgument { .. })),
                    "{bad}"
                );
            }
        }
    }

    mod seconds {
        use super::helper::*;
        use crate::ops::execute::{CommandKind, OpError};
        use crate::ops::helper::seconds;

        #[test]
        fn should_return_the_number_when_seconds_are_given() {
            let given = args(&[("seconds", "30")]);

            let result = seconds(CommandKind::Record, &given);

            assert_eq!(result.unwrap(), 30);
        }

        #[test]
        fn should_accept_the_longest_recording_when_it_is_600_seconds() {
            let given = args(&[("seconds", "600")]);

            let result = seconds(CommandKind::Record, &given);

            assert_eq!(result.unwrap(), 600);
        }

        #[test]
        fn should_fail_when_the_recording_is_longer_than_600_seconds() {
            let given = args(&[("seconds", "601")]);

            let result = seconds(CommandKind::Record, &given);

            assert!(matches!(result, Err(OpError::InvalidArgument { .. })));
        }

        #[test]
        fn should_fail_when_seconds_are_missing() {
            let given = args(&[]);

            let result = seconds(CommandKind::Record, &given);

            assert!(matches!(result, Err(OpError::MissingArgument { .. })));
        }

        #[test]
        fn should_fail_when_seconds_are_not_a_number() {
            let given = args(&[("seconds", "soon")]);

            let result = seconds(CommandKind::Record, &given);

            assert!(matches!(result, Err(OpError::InvalidArgument { .. })));
        }
    }

    mod file {
        use super::helper::*;
        use crate::ops::execute::{CommandKind, OpError};
        use crate::ops::helper::file;

        #[test]
        fn should_return_the_path_when_it_is_given() {
            let given = args(&[("file", "out.wav")]);

            let result = file(CommandKind::Record, &given);

            assert_eq!(result.unwrap(), "out.wav");
        }

        #[test]
        fn should_fail_when_the_file_is_missing() {
            let given = args(&[]);

            let result = file(CommandKind::Record, &given);

            assert!(matches!(result, Err(OpError::MissingArgument { .. })));
        }
    }
}
