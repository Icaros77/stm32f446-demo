use crate::args::arg::{Arg, ArgError, RawArg};
use crate::args::cli::CliError;
use crate::ops::{OpExecute, OpFactory, OpFactoryResult};

#[derive(Debug)]
pub enum ParseError {
    Empty,
    NoCommand,
    InvalidArgs {
        cmd: String,
        args: Vec<String>,
    },
    ArgError(ArgError),
    TooLong(usize),
    UnknownCommand(String),
}

impl From<ParseError> for CliError {
    fn from(err: ParseError) -> CliError {
        match err {
            ParseError::Empty => CliError::Empty,
            ParseError::NoCommand =>  CliError::Parse(String::from("No command has been provided")),
            ParseError::TooLong(len) => CliError::Parse(format!("Too many arguments: {}", len)),
            ParseError::ArgError(e) => e.into(),
            ParseError::InvalidArgs { cmd, args } => {
                CliError::Parse(format!(
                    "Invalid args passed to cmd {}. Args: {}",
                    cmd,
                    args.join(" "))
                )
            }
            ParseError::UnknownCommand(s) => CliError::Arg(format!("Unknown command: {}", s)),
        }
    }
}

pub(super) struct Parser;

impl Parser {

    const MAX_ARGUMENTS: usize = 8;

    /// we only keep it simple
    /// I could for example only accept ASCII chars, but for the moment this suffices
    pub fn command(raw_args: Vec<String>) -> Result<OpExecute, ParseError> {

        if raw_args.is_empty() {
            return Err(ParseError::Empty);
        }

        // we skip the first because it is usually the path of the executable
        // in any case we do not need it
        let raw_args = raw_args.into_iter()
            .skip(1)
            .map(RawArg::new)
            .collect::<Result<Vec<_>, _>>()?;

        // Only as demo
        if raw_args.len() > Self::MAX_ARGUMENTS {
            return Err(ParseError::TooLong(raw_args.len()));
        }

        let args: Vec<Arg> = raw_args
            .into_iter()
            .map(Arg::new)
            .collect();

        let (cmd, rest) = args.split_first().ok_or(ParseError::Empty)?;

        match OpFactory::get_cmd(cmd, rest) {
            OpFactoryResult::Exe(exe) => Ok(exe),
            OpFactoryResult::NoCommand => Err(ParseError::NoCommand),
            OpFactoryResult::InvalidArgs { cmd, args } => Err(ParseError::InvalidArgs {
                cmd, args,
            })
        }

    }
}