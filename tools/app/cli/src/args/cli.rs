
use crate::args::parser::Parser;
use crate::ops::OpExecute;

pub enum CliError {
    Empty,
    Arg(String),
    Parse(String),
}


impl std::fmt::Display for CliError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        write!(f, "Cli error: ")?;

        match self {
            CliError::Empty => write!(f, "No arguments given"),
            CliError::Arg(msg) => write!(f, "Argument: {}", msg),
            CliError::Parse(msg) => write!(f, "Parsing: {}", msg),
        }
    }
}

pub struct Cli;


impl Cli {

    /// Parse the raw command line input by the user
    /// Returns a CliExecute that will execute only what has been requested
    /// It fails if
    /// - the vec is empty
    /// - no recognizable [commands::CommandKind] has been passed in
    /// - too many arguments have been passed in [Parser::MAX_ARGUMENTS]
    /// - an argument is too long [crate::args::Arg::MAX_SIZE]
    pub fn parse(raw_args: Vec<String>) -> Result<OpExecute, CliError> {
        Ok(Parser::command(raw_args)?)
    }
}


