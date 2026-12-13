use crate::args::Arg;
use crate::ops::execute::{Command, CommandKind};
use crate::ops::helper::parse::{default_baud_rate, default_port, default_timeout_ms};
use crate::ops::helper::{FnMatches, Matcher};
use crate::ops::parser::OpParserContract;

pub struct SelftestOpParser;

impl OpParserContract for SelftestOpParser {

    type Output = Command;

    fn command(&self) -> &str {
        AsRef::<str>::as_ref(&CommandKind::Selftest)
    }

    fn parse(&self, args: &[Arg]) -> Option<Self::Output> {

        let bindings: FnMatches<3> = [
            crate::ops::helper::parse::port,
            crate::ops::helper::parse::baud_rate,
            crate::ops::helper::parse::timeout
        ];

        let matcher = Matcher::new(&bindings);

        let [
            port, 
            baud, 
            timeout
        ] = Matcher::try_match(&matcher, args);

        // Later a proper struct will be added to properly match arguments and move this logic to it
        let resolved_args = [
            port.unwrap_or_else(|| default_port("/dev/ttyACM0")),
            baud.unwrap_or_else(|| default_baud_rate("115200")),
            timeout.unwrap_or_else(|| default_timeout_ms("500"))
        ];

        // just as line of defense
        if resolved_args.len() != bindings.len() {
            return None;
        }

        // The below won't fail since we ran them before reaching this point
        Some(Command::new(
            CommandKind::Selftest,
            resolved_args.into_iter().collect()
        ))
    }
}